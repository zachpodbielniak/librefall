/*
 * lf-ui-character-windows.h - the skills tracker, the reputation window,
 * the achievements window and the achievement toast
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.5.  Three windows in the shape of World of Warcraft's
 * character panes (our own layout, on the classic 320x200 panel both
 * skins draw) over #LfSkillTracker, lf_reputation_collect() and
 * #LfAchievements, opened by their actions (`skills`, `reputation`,
 * `achievements`) and from the character sheet; and the toast on the
 * HUD that announces an achievement earned (`ui.achievement-toasts`).
 * See docs/ui/character-windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_CHARACTER_WINDOWS_H
#define LF_UI_CHARACTER_WINDOWS_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_SKILLS_WINDOW_NAME:
 *
 * The skills tracker's root (%LF_UI_WINDOW_KIND_SKILLS).
 */
#define LF_UI_SKILLS_WINDOW_NAME "SkillsWindow"

/**
 * LF_UI_REPUTATION_WINDOW_NAME:
 *
 * The reputation window's root (%LF_UI_WINDOW_KIND_REPUTATION).
 */
#define LF_UI_REPUTATION_WINDOW_NAME "ReputationWindow"

/**
 * LF_UI_ACHIEVEMENTS_WINDOW_NAME:
 *
 * The achievements window's root (%LF_UI_WINDOW_KIND_ACHIEVEMENTS).
 */
#define LF_UI_ACHIEVEMENTS_WINDOW_NAME "AchievementsWindow"

/**
 * LF_UI_ACHIEVEMENT_TOAST_NAME:
 *
 * The HUD frame of the achievement toast, always shown over the screen,
 * with the toast "...Box" (shown while a toast shows) holding "...Rim",
 * "...Back", "...Title", "...Name" and "...Points".
 */
#define LF_UI_ACHIEVEMENT_TOAST_NAME "HudAchievementToast"

/**
 * LF_UI_CHARACTER_WINDOW_ROWS:
 *
 * Rows of a character window's list shown at once.
 */
#define LF_UI_CHARACTER_WINDOW_ROWS (14)

/**
 * lf_ui_character_windows_install:
 * @ui: the UI manager
 * @session: the session they serve (weak)
 * @error: return location for a #GError
 *
 * Builds the three windows hidden, each as NAME > NAMEPanel (320 x 200)
 * with "NAMETitle", the list rows "NAMERow0" .. (buttons with "...Text",
 * "...Value", "...Back", "...Bar"), "NAMEDetails" and the buttons
 * "NAMEUp", "NAMEDown", "NAMEClose" and "NAMEFilter" (the reputation's
 * filter, the achievements' category); and the toast's HUD frame.
 * lf_ui_windows_install() calls it.
 *
 * Returns: %TRUE on success; %LF_ERROR_FAILED when they exist
 */
gboolean
lf_ui_character_windows_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_character_windows_handle_action:
 * @ui: the UI manager
 * @action: an input action
 *
 * `skills`, `reputation` and `achievements` open their window (closing
 * the other two) or close it.
 *
 * Returns: %TRUE when @action was one of them
 */
gboolean
lf_ui_character_windows_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_character_window_refresh:
 * @ui: the UI manager
 * @kind: %LF_UI_WINDOW_KIND_SKILLS, %LF_UI_WINDOW_KIND_REPUTATION or
 *   %LF_UI_WINDOW_KIND_ACHIEVEMENTS
 *
 * Reads the model again (open windows follow their model by themselves).
 *
 * Returns: %TRUE when the window exists
 */
gboolean
lf_ui_character_window_refresh(
	LfUiManager    *ui,
	LfUiWindowKind  kind
);

/**
 * lf_ui_character_window_get_row_count:
 * @ui: the UI manager
 * @kind: a character window
 *
 * Returns: the rows of its list (headers included)
 */
guint
lf_ui_character_window_get_row_count(
	LfUiManager    *ui,
	LfUiWindowKind  kind
);

/**
 * lf_ui_character_window_get_row_text:
 * @ui: the UI manager
 * @kind: a character window
 * @index: a row
 *
 * Returns: (transfer none) (nullable): the row's text and, after a tab,
 *   its value ("Short Blade\t45")
 */
const gchar *
lf_ui_character_window_get_row_text(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	guint           index
);

/**
 * lf_ui_character_window_select:
 * @ui: the UI manager
 * @kind: a character window
 * @key: a row's key: a skill nick, a faction id ("41"), an achievement id
 *
 * Returns: %TRUE when the row is listed and now selected
 */
gboolean
lf_ui_character_window_select(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	const gchar    *key
);

/**
 * lf_ui_character_window_get_selected:
 * @ui: the UI manager
 * @kind: a character window
 *
 * Returns: (transfer none) (nullable): the selected row's key
 */
const gchar *
lf_ui_character_window_get_selected(
	LfUiManager    *ui,
	LfUiWindowKind  kind
);

/**
 * lf_ui_character_window_get_details:
 * @ui: the UI manager
 * @kind: a character window
 *
 * Returns: (transfer none) (nullable): the details pane's text
 */
const gchar *
lf_ui_character_window_get_details(
	LfUiManager    *ui,
	LfUiWindowKind  kind
);

/**
 * lf_ui_character_window_get_title:
 * @ui: the UI manager
 * @kind: a character window
 *
 * Returns: (transfer none) (nullable): the window's title line
 */
const gchar *
lf_ui_character_window_get_title(
	LfUiManager    *ui,
	LfUiWindowKind  kind
);

/**
 * lf_ui_character_window_click:
 * @ui: the UI manager
 * @kind: a character window
 * @button: "Up", "Down", "Close" or "Filter"
 *
 * Clicks a button as the player would (scripts, tests).
 *
 * Returns: %TRUE when the button exists
 */
gboolean
lf_ui_character_window_click(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	const gchar    *button
);

/**
 * lf_ui_character_window_set_filter:
 * @ui: the UI manager
 * @kind: %LF_UI_WINDOW_KIND_REPUTATION (an #LfReputationFilter) or
 *   %LF_UI_WINDOW_KIND_ACHIEVEMENTS (0 all, 1 .. the categories in order)
 * @filter: the filter
 *
 * Returns: %TRUE when the window exists and takes a filter
 */
gboolean
lf_ui_character_window_set_filter(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	gint            filter
);

/**
 * lf_ui_achievement_toast_get_text:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the toast shown now ("Achievement
 *   earned\nNAME\nPOINTS points"), %NULL while none shows
 */
const gchar *
lf_ui_achievement_toast_get_text(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_CHARACTER_WINDOWS_H */
