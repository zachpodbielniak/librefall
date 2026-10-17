/*
 * lf-ui-delves.h - the delve window: the delves near, the tier, the
 *                  week's affixes, the companion
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 unit U12.5 (docs/delves/delves.org, "The delve window").  The
 * delve-board action opens it where the board stands (in towns and at
 * dungeons, lf_delves_board_available()): the region's delves nearest
 * first with the week's bountiful one, the tier (open tiers only), the
 * affixes at that tier, keys and the journey, the companion's role,
 * level and talent points, and Enter.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_DELVES_H
#define LF_UI_DELVES_H

#include <glib-object.h>
#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_DELVES_WINDOW_NAME:
 * The root frame of the delve window (%LF_UI_WINDOW_KIND_DELVES).
 */
#define LF_UI_DELVES_WINDOW_NAME "DelvesWindow"

/**
 * LF_UI_DELVES_ROWS:
 * The delve window's text lines (lf_ui_delves_get_line()): 0 the week,
 * 1 .. %LF_DELVES_BOARD_SIZE the delves, then the tier, the affixes,
 * the companion, the talents and the status line.
 */
#define LF_UI_DELVES_ROWS (14)

/**
 * lf_ui_delves_handle_action:
 * @ui: a UI manager
 * @action: an input action name
 *
 * "delve-board" opens the delve window (or closes it when open) where
 * the board stands; elsewhere it says so on the message line.
 *
 * Returns: %TRUE when the action was handled
 */
gboolean
lf_ui_delves_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_delves_open:
 * @ui: a UI manager
 *
 * Opens the delve window with the board's delves (built on first open),
 * the nearest selected and the highest open tier chosen.
 *
 * Returns: %TRUE when it opened (or was open); %FALSE with delves off
 */
gboolean
lf_ui_delves_open(LfUiManager *ui);

/**
 * lf_ui_delves_select:
 * @ui: a UI manager
 * @index: a delve of the window's list (0 the first)
 *
 * Returns: %TRUE when @index is listed
 */
gboolean
lf_ui_delves_select(
	LfUiManager *ui,
	guint        index
);

/**
 * lf_ui_delves_set_tier:
 * @ui: a UI manager
 * @tier: a tier
 *
 * Chooses the tier (clamped to the open tiers).
 *
 * Returns: the tier chosen
 */
gint
lf_ui_delves_set_tier(
	LfUiManager *ui,
	gint         tier
);

/**
 * lf_ui_delves_enter:
 * @ui: a UI manager
 *
 * What the Enter button does: starts the selected delve at the chosen
 * tier and closes the window; a refusal goes to the status line.
 *
 * Returns: %TRUE when the run started
 */
gboolean
lf_ui_delves_enter(LfUiManager *ui);

/**
 * lf_ui_delves_get_line:
 * @ui: a UI manager
 * @row: a line, below %LF_UI_DELVES_ROWS
 *
 * Returns: (transfer none) (nullable): the line's text while the window
 *   is open
 */
const gchar *
lf_ui_delves_get_line(
	LfUiManager *ui,
	guint        row
);

G_END_DECLS

#endif /* LF_UI_DELVES_H */
