/*
 * lf-ui-options-window.h - the options window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 (U4.7, m4-frontend); the option set follows Daggerfall Unity's
 * AdvancedSettingsWindow (MIT).  See docs/ui/windows.org.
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
 * Builds the options window as the hidden frame tree
 * %LF_UI_OPTIONS_WINDOW_NAME (strata fullscreen, a 320x200 panel)
 * with six pages, each a tab button `OptionsWindowTab0` ..
 * `OptionsWindowTab5`:
 *
 * - video: resolution (`video.width`/`video.height` presets),
 *   fullscreen, vsync, frame limit, field of view, intro, UI scale,
 *   crosshair, skin;
 * - audio: master, music and sound volume, music on/off, alternate
 *   music, positional sound, SoundFont (auto or a found file);
 * - controls: mouse sensitivity, invert y, head bobbing, toggle sneak,
 *   handedness, weapon swing mode and sensitivity, camera recoil, start
 *   camera;
 * - keys: every bound action; a click on a row waits for a key (Escape
 *   cancels, Backspace unbinds); the new key replaces the first binding;
 * - gameplay: start in dungeon, skip intro, random character,
 *   quick-start character, start cell, tutorial;
 * - enhancements: light scales, torch from items, loiter limit, enemy
 *   infighting, enhanced combat AI.
 *
 * Rows are `OptionsWindowRow<N>` (label; a click steps forward),
 * `OptionsWindowRow<N>Less` / `More` and `OptionsWindowRow<N>Value`;
 * `OptionsWindowStatus` reports the last save, `OptionsWindowClose`
 * closes.  Changes apply to the session's #LfConfig at once and are
 * written to the user YAML configuration (lf_config_get_user_yaml_path())
 * with lf_config_save_yaml_file(): the user file as it is (else the
 * configuration lf_config_find_yaml() finds, else the defaults) with only
 * the options and bindings edited here replaced, so command line
 * overrides of the run are never saved.  Options read at start-up are
 * marked and take effect on the next start; key bindings apply at once
 * (#LfConfig::binding-changed).
 * Opened from the pause menu's Options button and the title menu
 * (%LF_UI_WINDOW_KIND_OPTIONS).  lf_ui_windows_install() calls it.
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
