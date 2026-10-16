/*
 * lf-ui-effect-choice-window.h - the effect choice window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 integration: the list picker that answers the choices some effects
 * wait for (Create Item, Dispel Magic, Teleport, Identify; see
 * lf_effects_find_choice()).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_EFFECT_CHOICE_WINDOW_H
#define LF_UI_EFFECT_CHOICE_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_EFFECT_CHOICE_WINDOW_NAME:
 *
 * The root frame of the effect choice window.
 */
#define LF_UI_EFFECT_CHOICE_WINDOW_NAME "EffectChoiceWindow"

/**
 * lf_ui_effect_choice_window_create:
 * @ui: the #LfUiManager
 * @session: the session whose player is asked
 * @error: return location for a #GError
 *
 * Builds the hidden effect choice window: a list picker (PICK00I0.IMG)
 * titled with the effect's name, one row per choice
 * (lf_effects_get_choice_label()).  Picking a row answers with
 * lf_effects_choose(); a click beside the picker, or closing the window
 * any other way, cancels (index -1).  The HUD opens the window by
 * itself (%LF_UI_WINDOW_KIND_EFFECT_CHOICE) whenever the player's
 * effects wait for a choice and no other window is open.
 * lf_ui_windows_install() calls it.
 *
 * Returns: (transfer none): the root frame, or %NULL with @error set
 */
LfUiFrame *
lf_ui_effect_choice_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_effect_choice_window_get_effect_key:
 * @ui: the #LfUiManager
 *
 * The key of the effect the open window asks for (tests, addons).
 *
 * Returns: (transfer none) (nullable): the effect's key, %NULL while
 *   the window is closed
 */
const gchar *
lf_ui_effect_choice_window_get_effect_key(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_EFFECT_CHOICE_WINDOW_H */
