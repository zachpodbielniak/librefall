/*
 * lf-ui-options-window.h - the options window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0); implemented by U4.7 (m4-frontend), following
 * Daggerfall Unity's AdvancedSettingsWindow (MIT) for the option set.  See docs/design/m4-contract.org and
 * docs/ui/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_OPTIONS_WINDOW_H
#define LF_UI_OPTIONS_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_OPTIONS_WINDOW_NAME:
 *
 * Global name of the window's root frame.
 */
#define LF_UI_OPTIONS_WINDOW_NAME "OptionsWindow"

/**
 * lf_ui_options_window_create:
 * @ui: the UI manager
 * @session: the session it shows
 * @error: return location for a #GError
 *
 * Builds the options window: pages for video (fov, vsync, target fps, intro), audio (master, music, sfx volume, soundfont, music on/off, alternate music, positional sfx), controls (mouse sensitivity, invert y, head bobbing, handedness, weapon swing mode, camera recoil, toggle sneak) and gameplay (start in dungeon, skip intro, skip character creation, the enhancements: light scales, torch from items, loiter limit, enemy infighting, enhanced combat AI).  Changes apply to the session's #LfConfig at once and are written to the user YAML configuration (lf_config_get_user_yaml_path()) with lf_config_save_yaml_file() of a copy holding only the user's own options.  Opened from the pause menu and from the title menu, as the hidden frame tree %LF_UI_OPTIONS_WINDOW_NAME (strata
 * fullscreen, classic 320x200 layout).  lf_ui_windows_install() calls
 * it.  Until U4.7 lands the root is an empty panel.
 *
 * Returns: (transfer none) (nullable): the root frame, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_options_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

G_END_DECLS

#endif /* LF_UI_OPTIONS_WINDOW_H */
