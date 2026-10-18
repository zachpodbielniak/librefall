/*
 * lf-ui-crafting-window.h - the notice board: crafting orders, writs and
 * the realm professions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.2.  One 320x200 window with five tabs: Board (the open
 * crafting orders; Claim, Post an order), Mine (what the player asked
 * for and what they hold; Craft it, Give up, Withdraw), Writs (today's
 * writs; Craft for the reward), Crafter (the realm professions and their
 * recipes; Craft from the realm materials, Learn a profession) and
 * Materials (the realm materials; Withdraw into the bag, Deposit the
 * whole bag).  The window acts only through the session's
 * #LfOnlineCrafting; the server decides everything.  See
 * docs/manual/online.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_CRAFTING_WINDOW_H
#define LF_UI_CRAFTING_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "ui/lf-ui-manager.h"
#include "online/lf-online-crafting.h"

G_BEGIN_DECLS

/**
 * LF_UI_CRAFTING_WINDOW_NAME:
 *
 * The notice board window's root (%LF_UI_WINDOW_KIND_CRAFTING_ORDERS).
 * Its parts: "CraftingWindowTitle", "...Purse", the tabs "...Board",
 * "...Mine", "...Writs", "...Crafter", "...Materials", the rows
 * "...Row0" .. "...Row7", "...Prev", "...Next", "...Status", the actions
 * "...Action0" .. "...Action2" and "...Close".
 */
#define LF_UI_CRAFTING_WINDOW_NAME "CraftingWindow"

/**
 * LF_UI_CRAFTING_WINDOW_ROWS:
 *
 * The rows one page of the window shows.
 */
#define LF_UI_CRAFTING_WINDOW_ROWS (8)

/**
 * lf_ui_crafting_window_set_crafting:
 * @ui: the UI manager
 * @crafting: (nullable): the session's crafting end, %NULL when offline
 *
 * What the window acts through (the online feature sets it); clearing it
 * closes the window.
 */
void
lf_ui_crafting_window_set_crafting(
	LfUiManager      *ui,
	LfOnlineCrafting *crafting
);

/**
 * lf_ui_crafting_window_get_crafting:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the crafting end
 */
LfOnlineCrafting *
lf_ui_crafting_window_get_crafting(LfUiManager *ui);

/**
 * lf_ui_crafting_window_open:
 * @ui: the UI manager
 *
 * Opens the notice board on the Board tab (online only).
 *
 * Returns: %TRUE when open
 */
gboolean
lf_ui_crafting_window_open(LfUiManager *ui);

/**
 * lf_ui_crafting_window_click:
 * @ui: the UI manager
 * @part: a part name without the "CraftingWindow" prefix ("Board",
 *   "Row0", "Action0", ...)
 *
 * Clicks a shown button of the open window (scripts, tests).
 *
 * Returns: %TRUE when a button was clicked
 */
gboolean
lf_ui_crafting_window_click(
	LfUiManager *ui,
	const gchar *part
);

/**
 * lf_ui_crafting_window_get_row:
 * @ui: the UI manager
 * @row: 0 .. %LF_UI_CRAFTING_WINDOW_ROWS - 1
 *
 * Returns: (transfer none) (nullable): the row's text, %NULL when closed
 *   or empty
 */
const gchar *
lf_ui_crafting_window_get_row(
	LfUiManager *ui,
	guint        row
);

/**
 * lf_ui_crafting_window_get_status:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the status line, %NULL when closed
 */
const gchar *
lf_ui_crafting_window_get_status(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_CRAFTING_WINDOW_H */
