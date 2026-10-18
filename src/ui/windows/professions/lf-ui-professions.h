/*
 * lf-ui-professions.h - the professions, recipes and materials bag windows, the fishing HUD
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.1 (docs/professions/professions.org, "On screen").  With
 * professions.enabled: the professions window (the professions action:
 * learn, train ranks, choose a specialisation), the recipes window
 * (learn recipes, craft with the station's timing act), the materials
 * bag window (the materials-bag action: stacks by tier, eat, choose a
 * bait); with fishing.enabled the fishing HUD (the cast's state and the
 * bite's timing act).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_PROFESSIONS_H
#define LF_UI_PROFESSIONS_H

#include <glib-object.h>
#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_PROFESSIONS_WINDOW_NAME:
 *
 * The root frame of the professions window (%LF_UI_WINDOW_KIND_PROFESSIONS).
 */
#define LF_UI_PROFESSIONS_WINDOW_NAME "ProfessionsWindow"

/**
 * LF_UI_RECIPES_WINDOW_NAME:
 *
 * The root frame of the recipes window (%LF_UI_WINDOW_KIND_RECIPES).
 */
#define LF_UI_RECIPES_WINDOW_NAME "RecipesWindow"

/**
 * LF_UI_MATERIALS_BAG_WINDOW_NAME:
 *
 * The root frame of the materials bag window
 * (%LF_UI_WINDOW_KIND_MATERIALS_BAG).
 */
#define LF_UI_MATERIALS_BAG_WINDOW_NAME "MaterialsBagWindow"

/**
 * LF_UI_FISHING_HUD_NAME:
 *
 * The fishing HUD frame.
 */
#define LF_UI_FISHING_HUD_NAME "HudFishing"

/**
 * LF_UI_PROFESSIONS_ROWS:
 *
 * The rows of each of the three windows' lists.
 */
#define LF_UI_PROFESSIONS_ROWS (15)

/**
 * lf_ui_professions_install:
 * @ui: a UI manager
 * @session: the session
 * @error: return location for a #GError
 *
 * Builds the fishing HUD and follows the session's professions and
 * fishing; the windows are built on first open.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_ui_professions_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_professions_handle_action:
 * @ui: a UI manager
 * @action: an input action name
 *
 * "professions" and "materials-bag" open their windows (or close them
 * when open), with professions.enabled; "fish" strikes a running
 * craft's timing act while the recipes window shows it.
 *
 * Returns: %TRUE when the action was handled
 */
gboolean
lf_ui_professions_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_professions_open:
 * @ui: a UI manager
 * @kind: %LF_UI_WINDOW_KIND_PROFESSIONS, _RECIPES or _MATERIALS_BAG
 * @profession: (nullable): the recipes window's profession (the
 *   professions window's selection when %NULL)
 *
 * Returns: %TRUE when the window opened (or was open)
 */
gboolean
lf_ui_professions_open(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	const gchar    *profession
);

/**
 * lf_ui_professions_select:
 * @ui: a UI manager
 * @kind: one of the three windows
 * @row: a row of its list
 *
 * Clicks a row (what a mouse click does).
 *
 * Returns: %TRUE when the row holds an entry
 */
gboolean
lf_ui_professions_select(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	guint           row
);

/**
 * lf_ui_professions_get_line:
 * @ui: a UI manager
 * @kind: one of the three windows
 * @row: a list row (below %LF_UI_PROFESSIONS_ROWS) or, from 100 on,
 *   a detail line (100 + n)
 *
 * Returns: (transfer none) (nullable): the text shown there while the
 *   window is open
 */
const gchar *
lf_ui_professions_get_line(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	guint           row
);

/**
 * lf_ui_professions_get_hud:
 * @ui: a UI manager
 *
 * Returns: (transfer none) (nullable): the fishing HUD's line while it
 *   shows
 */
const gchar *
lf_ui_professions_get_hud(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_PROFESSIONS_H */
