/*
 * lf-ui-survival-window.h - the survival pack page
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps (G10, M13 U13.7 / U13.10).  A 320x200 page of the needs (each
 * one's stage and value), the felt and natural temperature with the worn
 * warmth, and the survival pack's provisions, one chosen: Item chooses
 * the next, Use eats or drinks it, fills and drinks from a waterskin,
 * lights a fire with firewood or the tinderbox, or makes camp with a
 * bedroll or tent; Drink, Fire and Camp do so directly.  The
 * survival-pack action (unbound by default) toggles it.  See
 * docs/survival/survival.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_SURVIVAL_WINDOW_H
#define LF_UI_SURVIVAL_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_UI_SURVIVAL_WINDOW_NAME:
 *
 * Global name of the survival page's root frame
 * (%LF_UI_WINDOW_KIND_SURVIVAL).  Parts: "SurvivalWindowTitle",
 * "SurvivalWindowLine0" .. "SurvivalWindowLine15",
 * "SurvivalWindowStatus" and the buttons "SurvivalWindowItem",
 * "SurvivalWindowUse", "SurvivalWindowDrink", "SurvivalWindowFire",
 * "SurvivalWindowCamp", "SurvivalWindowClose".
 */
#define LF_UI_SURVIVAL_WINDOW_NAME "SurvivalWindow"

/**
 * LF_UI_SURVIVAL_WINDOW_ROWS:
 *
 * Lines on the page: the five needs, the temperature, the pack's
 * heading and up to nine provisions (scrolled to keep the chosen one
 * in view).
 */
#define LF_UI_SURVIVAL_WINDOW_ROWS (16)

/**
 * lf_ui_survival_window_open:
 * @ui: the UI manager
 *
 * Opens the page (built on first use), the first provision in the pack
 * chosen.
 *
 * Returns: %FALSE without a session's survival, or with survival off
 */
gboolean
lf_ui_survival_window_open(LfUiManager *ui);

/**
 * lf_ui_survival_window_handle_action:
 * @ui: the UI manager
 * @action: an input action
 *
 * `survival-pack` toggles the page.
 *
 * Returns: %TRUE when the action was the survival page's
 */
gboolean
lf_ui_survival_window_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_survival_window_click:
 * @ui: the UI manager
 * @part: a button's part name after "SurvivalWindow" ("Use", "Close")
 *
 * Returns: %TRUE when the open page had the shown button and it was
 *   clicked
 */
gboolean
lf_ui_survival_window_click(
	LfUiManager *ui,
	const gchar *part
);

/**
 * lf_ui_survival_window_get_line:
 * @ui: the UI manager
 * @row: a row of the page, 0 .. %LF_UI_SURVIVAL_WINDOW_ROWS - 1
 *
 * Returns: (transfer full) (nullable): the row's text (the chosen
 *   provision's row starts with "> "), %NULL when the page is closed or
 *   the row empty
 */
gchar *
lf_ui_survival_window_get_line(
	LfUiManager *ui,
	guint        row
);

/**
 * lf_ui_survival_window_get_chosen:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the chosen provision's id
 *   ("rations"), %NULL when the page is closed or the pack empty
 */
const gchar *
lf_ui_survival_window_get_chosen(LfUiManager *ui);

/**
 * lf_ui_survival_window_get_status:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the status line (what the last
 *   button did), %NULL when the page is closed
 */
const gchar *
lf_ui_survival_window_get_status(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_SURVIVAL_WINDOW_H */
