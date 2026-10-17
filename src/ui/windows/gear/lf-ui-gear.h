/*
 * lf-ui-gear.h - gear tiers on screen: borders, the banner, the loot codex
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.1 (docs/items/tiers.org, "On screen").  With loot.tiers
 * on: item lists (inventory, loot, trade, the action bars) frame every
 * tiered item in its tier's colour, the inventory's info box names it in
 * that colour with its tier lines and the item services' buttons, the
 * HUD shows a banner when a rare or better piece is picked up, and the
 * loot codex window (the loot-codex action) lists the tiers and
 * legendaries found.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_GEAR_H
#define LF_UI_GEAR_H

#include <glib-object.h>
#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_LOOT_CODEX_WINDOW_NAME:
 *
 * The root frame of the loot codex window (%LF_UI_WINDOW_KIND_LOOT_CODEX).
 */
#define LF_UI_LOOT_CODEX_WINDOW_NAME "LootCodexWindow"

/**
 * LF_UI_LOOT_BANNER_NAME:
 *
 * The HUD's pickup banner frame.
 */
#define LF_UI_LOOT_BANNER_NAME "HudLootBanner"

/**
 * LF_UI_LOOT_BANNER_SECONDS:
 *
 * How long the banner shows (the last second fades).
 */
#define LF_UI_LOOT_BANNER_SECONDS (3.5)

/**
 * LF_UI_LOOT_CODEX_ROWS:
 *
 * The codex window's text rows.
 */
#define LF_UI_LOOT_CODEX_ROWS (18)

/**
 * lf_ui_gear_install:
 * @ui: a UI manager
 * @session: the session
 * @error: return location for a #GError
 *
 * Builds the banner and follows the session's #LfGear (its
 * #LfGear::banner); the codex window is built on first open.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_ui_gear_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_gear_handle_action:
 * @ui: a UI manager
 * @action: an input action name
 *
 * "loot-codex" opens the codex (or closes it when open), with
 * loot.tiers on.
 *
 * Returns: %TRUE when the action was handled
 */
gboolean
lf_ui_gear_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_gear_update:
 * @ui: a UI manager
 * @delta: seconds since the last update
 *
 * Ages and fades the banner (the session's pre-update does it in game).
 */
void
lf_ui_gear_update(
	LfUiManager *ui,
	gdouble      delta
);

/**
 * lf_ui_gear_get_banner:
 * @ui: a UI manager
 *
 * Returns: (transfer none) (nullable): the banner's text while it shows
 */
const gchar *
lf_ui_gear_get_banner(LfUiManager *ui);

/**
 * lf_ui_gear_show_banner:
 * @ui: a UI manager
 * @item: a piece
 *
 * Shows the banner for @item now (what #LfGear::banner does).
 */
void
lf_ui_gear_show_banner(
	LfUiManager *ui,
	LfItem      *item
);

/**
 * lf_ui_gear_open_codex:
 * @ui: a UI manager
 *
 * Returns: %TRUE when the codex window opened (or was open)
 */
gboolean
lf_ui_gear_open_codex(LfUiManager *ui);

/**
 * lf_ui_gear_get_codex_line:
 * @ui: a UI manager
 * @row: a row, below %LF_UI_LOOT_CODEX_ROWS
 *
 * Returns: (transfer none) (nullable): the text of the codex row shown
 */
const gchar *
lf_ui_gear_get_codex_line(
	LfUiManager *ui,
	guint        row
);

G_END_DECLS

#endif /* LF_UI_GEAR_H */
