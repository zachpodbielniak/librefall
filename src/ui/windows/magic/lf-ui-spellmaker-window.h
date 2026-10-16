/*
 * lf-ui-spellmaker-window.h - the spellmaker
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0); implemented by U5.4 (m5-windows), following
 * Daggerfall Unity's DaggerfallSpellMakerWindow and
 * DaggerfallEffectSettingsEditorWindow (MIT License, Copyright (C) 2009-2023
 * Daggerfall
 * Workshop).  See docs/design/m5-contract.org and docs/ui/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_SPELLMAKER_WINDOW_H
#define LF_UI_SPELLMAKER_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_SPELLMAKER_WINDOW_NAME:
 *
 * Global name of the window's root frame.
 */
#define LF_UI_SPELLMAKER_WINDOW_NAME "SpellmakerWindow"

/**
 * lf_ui_spellmaker_window_create:
 * @ui: the UI manager
 * @session: the session it shows
 * @error: return location for a #GError
 *
 * Builds the mages guild spellmaker (INFO01I0.IMG / MASK04I0.IMG layout): up
 * to three effects picked by group and subgroup
 * (lf_effect_registry_get_group_names() and
 * lf_effect_registry_get_templates_in_group() at
 * %LF_MAGIC_STATION_SPELLMAKER), the effect settings editor (duration,
 * chance, magnitude spinners), target and element buttons restricted to what
 * every effect allows, the icon picker, the name, the gold and spell point
 * costs (lf_magic_total_costs()); buying spends the gold and adds the spell
 * to the player's spellbook.  Opening it is allowed with `debug.spellmaker-
 * anywhere` until M6 gates it to the mages guild.  The hidden frame tree
 * %LF_UI_SPELLMAKER_WINDOW_NAME.  lf_ui_windows_install() calls it.
 * Frame names and behaviour: docs/ui/magic-windows.org.
 *
 * Returns: (transfer none) (nullable): the root frame, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_spellmaker_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

G_END_DECLS

#endif /* LF_UI_SPELLMAKER_WINDOW_H */
