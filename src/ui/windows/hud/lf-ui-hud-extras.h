/*
 * lf-ui-hud-extras.h - large HUD, mode icon, near-death warning, riding
 *   view and tooltips
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Daggerfall Unity's HUDLarge,
 * HUDInteractionModeIcon, HUDFlickerController, TransportManager's
 * riding view and ToolTip (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop), as frames beside the classic HUD (lf-ui-hud.h):
 * addons may hide, move or replace them like any built-in frame.  See
 * docs/ui/hud-extras.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_HUD_EXTRAS_H
#define LF_UI_HUD_EXTRAS_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_UI_HUD_EXTRAS_NAME:
 *
 * Global name of the extras' root frame (fills the screen, takes no
 * clicks itself).  Its parts: "HudNearDeath" (the red veil),
 * "HudRidingView" (the horse's or cart's art), "HudModeIcon" (the
 * activation mode), "HudLarge" (the large HUD bar; its parts
 * "HudLargeColor", "HudLargeHead", "HudLargeHealth", "HudLargeFatigue",
 * "HudLargeMagicka", "HudLargeMode", "HudLargeHeading" and the buttons
 * "HudLargeOptions", "HudLargeSpellbook", "HudLargeInventory",
 * "HudLargeSheathe", "HudLargeUseMagicItem", "HudLargeTransport",
 * "HudLargeMap", "HudLargeRest", "HudLargeCompass", "HudLargeHeadButton"),
 * "HudEscortFace0" .. "HudEscortFace2" (#LfEscortFaces), and
 * "HudTooltip" with "HudTooltipBack".
 */
#define LF_UI_HUD_EXTRAS_NAME "HudExtras"

/**
 * LF_UI_HUD_LARGE_HEIGHT:
 *
 * The large HUD bar's height (MAIN00I0.IMG, 320 x 46).
 */
#define LF_UI_HUD_LARGE_HEIGHT (46.0f)

/**
 * LF_UI_HUD_NEAR_DEATH_INJURED:
 *
 * HUDFlickerController.injuredThreshold: below this share of the
 * health a hit makes the view flicker red.
 */
#define LF_UI_HUD_NEAR_DEATH_INJURED (0.4f)

/**
 * LF_UI_HUD_NEAR_DEATH_WOUNDED:
 *
 * HUDFlickerController.woundedThreshold: below this share the red
 * throb goes on.
 */
#define LF_UI_HUD_NEAR_DEATH_WOUNDED (0.2f)

/**
 * LF_UI_HUD_NEAR_DEATH_FLICKER_SECONDS:
 *
 * How long a hit's fast flicker lasts.
 */
#define LF_UI_HUD_NEAR_DEATH_FLICKER_SECONDS (1.5)

/**
 * lf_ui_hud_extras_create:
 * @ui: the UI manager
 * @session: the session (weak)
 * @error: return location for a #GError
 *
 * Builds the extras (lf_ui_parity_install() calls it).  They follow
 * `ui.large-hud`, `ui.interaction-mode-icon`, `ui.tooltips` and
 * `enhancements.near-death-warning` at run time, and hide while a
 * built-in window is open.
 *
 * Returns: (transfer none) (nullable): the root, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_hud_extras_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_hud_extras_update:
 * @ui: the UI manager
 * @elapsed: seconds since the last update
 *
 * One update of every extra (the root's OnUpdate calls it; tests call
 * it directly).
 */
void
lf_ui_hud_extras_update(
	LfUiManager *ui,
	gdouble      elapsed
);

/**
 * lf_ui_hud_extras_get_near_death_alpha:
 * @ui: the UI manager
 *
 * Returns: the red veil's opacity of the last update (0 without one)
 */
gfloat
lf_ui_hud_extras_get_near_death_alpha(LfUiManager *ui);

/**
 * lf_ui_hud_extras_set_tooltip:
 * @ui: the UI manager
 * @frame_name: a frame's global name
 * @text: (nullable): its tooltip, %NULL removes it
 *
 * ToolTip for any frame: while the pointer rests on it (OnEnter until
 * OnLeave) and `ui.tooltips` is on, "HudTooltip" shows @text under the
 * frame.  A frame that has OnEnter or OnLeave scripts of its own keeps
 * them and gets no tooltip.
 *
 * Returns: %TRUE when the frame exists and took the tooltip
 */
gboolean
lf_ui_hud_extras_set_tooltip(
	LfUiManager *ui,
	const gchar *frame_name,
	const gchar *text
);

/**
 * lf_ui_hud_extras_get_tooltip:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the tooltip shown, %NULL for none
 */
const gchar *
lf_ui_hud_extras_get_tooltip(LfUiManager *ui);

/**
 * lf_ui_hud_extras_get_weapon_offset:
 * @ui: the UI manager
 *
 * How far the first-person weapon and casting hands stand above the
 * large HUD (Daggerfall Unity FPSWeapon weaponOffsetHeight): the bar's
 * height in screen pixels while it shows and is docked, or undocked
 * with `ui.large-hud-undocked-offset-weapon`; else 0.  The last layout's
 * canvas scale converts it.
 *
 * Returns: screen pixels
 */
gfloat
lf_ui_hud_extras_get_weapon_offset(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_HUD_EXTRAS_H */
