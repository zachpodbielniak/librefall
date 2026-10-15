/*
 * lf-ui-hud.h - the classic HUD frame tree
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract (U2.0); implemented by U2.7 (UI core + classic HUD).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_HUD_H
#define LF_UI_HUD_H

#include <glib-object.h>
#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_HUD_MESSAGE_SECONDS:
 *
 * How long a HUD message stays on the message line.
 */
#define LF_UI_HUD_MESSAGE_SECONDS (4.0)

/**
 * lf_ui_hud_create:
 * @ui: the UI manager
 * @session: the session the HUD shows
 * @error: return location for a #GError
 *
 * Builds the built-in HUD as named frames under %LF_UI_HUD_NAME:
 * `HudCompass` (heading, from the session's look yaw), `HudVitals`
 * (health, fatigue, magicka bars; full until entities exist in M3),
 * `HudMessages` (the message line fed by #LfSession::message, one
 * message every %LF_UI_HUD_MESSAGE_SECONDS) and `HudCrosshair`
 * (`ui.crosshair`).  Addons can hide or replace any of them by name.
 * The frames register for UI events (docs/ui/events.org) and update from
 * the session in their OnUpdate scripts.
 *
 * Returns: %TRUE on success; %LF_ERROR_FAILED when the HUD exists
 */
gboolean
lf_ui_hud_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_hud_add_message:
 * @ui: the UI manager holding the HUD
 * @text: a message
 *
 * Queues a message on `HudMessages` (what #LfSession::message does).
 *
 * Returns: %FALSE when there is no HUD
 */
gboolean
lf_ui_hud_add_message(
	LfUiManager *ui,
	const gchar *text
);

G_END_DECLS

#endif /* LF_UI_HUD_H */
