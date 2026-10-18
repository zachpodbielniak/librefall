/*
 * lf-ui-survival.h - the survival indicators on the HUD (M13, U13.7)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The HUD piece "survival" (frame HudSurvival, a placed piece of the M8
 * HUD layout, bottom left above the vitals): five small classic-style
 * bars with a letter each, hunger (F), thirst (D), sleep (R), wetness
 * (W) and the felt temperature (T, blue for cold, red for hot), coloured
 * by stage and filled toward the need's last stage.  Shown while
 * survival.enabled and survival.hud are on.  See
 * docs/survival/survival.org and docs/ui/hud-layout.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_SURVIVAL_H
#define LF_UI_SURVIVAL_H

#include <glib-object.h>

#include "lf-types.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_SURVIVAL_HUD_NAME:
 *
 * The global name of the survival indicators' frame (the HUD layout's
 * piece "survival").
 */
#define LF_UI_SURVIVAL_HUD_NAME "HudSurvival"

/**
 * lf_ui_survival_install:
 * @ui: the UI manager (lf_ui_windows_install() ran)
 * @session: the session
 * @error: return location for a #GError
 *
 * Builds the indicators (hidden), adds the piece "survival" to the
 * session's HUD layout and refreshes them on every drawn frame.
 *
 * Returns: %TRUE when installed (or already)
 */
gboolean
lf_ui_survival_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_survival_refresh:
 * @ui: the UI manager
 *
 * Refreshes the indicators from the session's survival now (every drawn
 * frame does).
 */
void
lf_ui_survival_refresh(LfUiManager *ui);

/**
 * lf_ui_survival_get_hud:
 * @ui: the UI manager
 *
 * Returns: (nullable): the indicators' last refresh as text ("F2 D0 R1
 *   W0 T-1": each letter with its stage), %NULL while hidden
 */
const gchar *
lf_ui_survival_get_hud(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_SURVIVAL_H */
