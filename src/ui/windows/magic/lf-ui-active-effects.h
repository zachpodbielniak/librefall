/*
 * lf-ui-active-effects.h - the HUD's active spell icons
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0); implemented by U5.4 (m5-windows), following
 * Daggerfall Unity's HUDActiveSpells (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop).  See docs/design/m5-contract.org and
 * docs/ui/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_ACTIVE_EFFECTS_H
#define LF_UI_ACTIVE_EFFECTS_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_ACTIVE_EFFECTS_NAME:
 *
 * Global name of the icon row's frame.
 */
#define LF_UI_ACTIVE_EFFECTS_NAME "HudActiveEffects"

/**
 * lf_ui_active_effects_create:
 * @ui: the UI manager
 * @session: the session it shows
 * @error: return location for a #GError
 *
 * Builds the active effect icons (DFU HUDActiveSpells): one icon per
 * live bundle of the player that shows icons (#LfEffectProperties
 * .show_spell_icon), self-cast spells in the top row and other spells,
 * diseases and poisons below, blinking when their rounds run low; the
 * icons come from the user's ICON00I0.IMG spell icon sheet (or a mod's
 * icon pack).  Follows #LfEffectManager::bundle-assigned and
 * ::bundle-removed of the player.  A shown frame named
 * %LF_UI_ACTIVE_EFFECTS_NAME at the top left, under HudFrame when it
 * exists (strata low).  lf_ui_windows_install() calls it.
 *
 * Returns: (transfer none) (nullable): the frame, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_active_effects_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

G_END_DECLS

#endif /* LF_UI_ACTIVE_EFFECTS_H */
