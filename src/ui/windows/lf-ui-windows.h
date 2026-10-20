/*
 * lf-ui-windows.h - the built-in M3 windows and their routing
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.7 (windows).  Window layouts
 * and behaviour follow Daggerfall Unity's DaggerfallInventoryWindow,
 * DaggerfallPauseOptionsWindow, DaggerfallUnitySaveGameWindow and the
 * death screen of PlayerDeath (MIT).  See docs/ui/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_WINDOWS_H
#define LF_UI_WINDOWS_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * lf_ui_windows_install:
 * @ui: the UI manager
 * @session: the session the windows show
 * @error: return location for a #GError
 *
 * Creates every built-in window hidden (`InventoryWindow`, `LootWindow`,
 * `PauseMenu`, `SaveLoadWindow`, `DeathScreen`, and from M4
 * `CharacterSheetWindow`, `RestWindow`, `OptionsWindow`, from M5
 * `SpellbookWindow`, `SpellmakerWindow`, `PotionMakerWindow`,
 * `ItemMakerWindow`, `UseMagicItemWindow` and the shown HUD icon row
 * `HudActiveEffects`; see each window's header) and connects them to the session: #LfSession::container-opened
 * opens the loot window, #LfSession::player-died the death screen.  The
 * windows are ordinary named frames: addons may hide, replace or extend
 * them (M10).  Last, lf_ui_parity_install() adds the M7 parity windows
 * (book reader, transport, player history, input box, teleport popup)
 * and the HUD extras.
 *
 * Returns: %TRUE on success; %LF_ERROR_FAILED when installed already
 */
gboolean
lf_ui_windows_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_windows_open:
 * @ui: the UI manager
 * @kind: a window (not %LF_UI_WINDOW_KIND_LOOT: use
 *   lf_ui_windows_open_loot())
 *
 * Shows the window on top of the others and fires the
 * `WINDOW_OPENED` UI event ("window": the kind's nick).  The crafting
 * stations (%LF_UI_WINDOW_KIND_SPELLMAKER, %LF_UI_WINDOW_KIND_POTION_MAKER,
 * %LF_UI_WINDOW_KIND_ITEM_MAKER) open from a guild window that grants
 * them to a member of sufficient rank (the mages guild, the covens)
 * or anywhere with `debug.spellmaker-anywhere`.
 *
 * Returns: %FALSE when the windows are not installed or the window may
 *   not open
 */
gboolean
lf_ui_windows_open(
	LfUiManager     *ui,
	LfUiWindowKind   kind
);

/**
 * lf_ui_windows_open_loot:
 * @ui: the UI manager
 * @container: the container to show beside the inventory
 *
 * Returns: %FALSE when the windows are not installed
 */
gboolean
lf_ui_windows_open_loot(
	LfUiManager *ui,
	LfContainer *container
);

/**
 * lf_ui_windows_close:
 * @ui: the UI manager
 * @kind: a window
 *
 * Fires `WINDOW_CLOSED` when it was open.
 *
 * Returns: %TRUE when it was open
 */
gboolean
lf_ui_windows_close(
	LfUiManager    *ui,
	LfUiWindowKind  kind
);

/**
 * lf_ui_windows_is_open:
 * @ui: the UI manager
 * @kind: a window
 *
 * Returns: %TRUE when @kind is shown
 */
gboolean
lf_ui_windows_is_open(
	LfUiManager    *ui,
	LfUiWindowKind  kind
);

/**
 * lf_ui_windows_any_open:
 * @ui: the UI manager
 *
 * Returns: %TRUE while any built-in window is shown; the game then frees
 *   the pointer and pauses the simulation (as classic)
 */
gboolean
lf_ui_windows_any_open(LfUiManager *ui);

/**
 * lf_ui_windows_handle_action:
 * @ui: the UI manager
 * @action: an input action that went down ("inventory", "pause", ...)
 *
 * Routing of the window keys, before the game sees them:
 *
 * - `inventory`: toggles the inventory (closes the loot window);
 * - `character-sheet`, `rest` (M4): toggle the character sheet and the
 *   rest window, closing other windows first;
 * - `cast-spell`, `spellbook` (M5): toggle the spellbook, and
 *   `use-magic-item` the use magic item window, the same way;
 * - `pause`: closes the topmost window, or with none open and the
 *   pointer free opens the pause menu (the game frees a captured
 *   pointer first);
 * - `transport`, `notebook`, `status` (M7 parity): first asked of
 *   lf_ui_parity_handle_action();
 * - `automap` (M): the local map, then the world map, then closed.
 *   `travel-map` (unbound) toggles the world map directly;
 * - any action while the death screen shows is consumed.
 *
 * Returns: %TRUE when a window consumed the action
 */
gboolean
lf_ui_windows_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_windows_map_wheel:
 * @ui: the UI manager
 * @notches: wheel notches, positive zooming in
 * @x: the pointer, in the same space as frame rectangles
 * @y: its Y
 *
 * The open map takes the wheel: the travel map (about the pointer),
 * the dungeon automap, the town map, then the one map window or the
 * held map.  The overview of the travel map eats the wheel without
 * zooming.
 *
 * Returns: %TRUE when a map consumed the wheel
 */
gboolean
lf_ui_windows_map_wheel(
	LfUiManager *ui,
	gfloat       notches,
	gfloat       x,
	gfloat       y
);

G_END_DECLS

#endif /* LF_UI_WINDOWS_H */
