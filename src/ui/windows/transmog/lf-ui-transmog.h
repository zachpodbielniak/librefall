/*
 * lf-ui-transmog.h - the appearance collection window and the transmog window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.2 (docs/items/transmog.org, "On screen").  The
 * presentation of #LfTransmog:
 *
 *  - the collections window (%LF_UI_WINDOW_KIND_COLLECTIONS, the
 *    "collections" action): the appearances of one slot, filtered to
 *    all, collected or uncollected, with the collected count of the
 *    slot and of everything; picking one previews it on the paper doll;
 *    favourites;
 *  - the transmog window (%LF_UI_WINDOW_KIND_TRANSMOG, the "transmog"
 *    action, the button of tailors' and armourers' counters): the
 *    equipped items, the looks each can take and their cost, hidden
 *    looks, outfits.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_TRANSMOG_H
#define LF_UI_TRANSMOG_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"
#include "transmog/lf-transmog.h"

G_BEGIN_DECLS

/**
 * LF_UI_COLLECTIONS_WINDOW_NAME:
 *
 * The collections window's root frame (%LF_UI_WINDOW_KIND_COLLECTIONS).
 * Its parts: "...Title", "...Count", "...SlotCount", "...SlotPrev",
 * "...SlotName", "...SlotNext", "...Filter", "...Row0" .. (buttons),
 * "...Up", "...Down", "...Favorite", "...Info", "...Doll*" (the paper
 * doll) and "...Close".
 */
#define LF_UI_COLLECTIONS_WINDOW_NAME "CollectionsWindow"

/**
 * LF_UI_TRANSMOG_WINDOW_NAME:
 *
 * The transmog window's root frame (%LF_UI_WINDOW_KIND_TRANSMOG).  Its
 * parts: "...Title", "...Gold", "...Item0" .. (buttons), "...Look0" ..
 * (buttons), "...Up", "...Down", "...Cost", "...Apply", "...Reset",
 * "...OutfitPrev", "...OutfitName", "...OutfitNext", "...OutfitSave",
 * "...OutfitWear", "...OutfitDelete", "...Message" and "...Close".
 */
#define LF_UI_TRANSMOG_WINDOW_NAME "TransmogWindow"

/**
 * LF_UI_COLLECTIONS_ROWS:
 *
 * Appearance rows of the collections window.
 */
#define LF_UI_COLLECTIONS_ROWS (10)

/**
 * LF_UI_TRANSMOG_ITEM_ROWS:
 *
 * Equipped-item rows of the transmog window (one per slot with a look).
 */
#define LF_UI_TRANSMOG_ITEM_ROWS (13)

/**
 * LF_UI_TRANSMOG_LOOK_ROWS:
 *
 * Look rows of the transmog window.
 */
#define LF_UI_TRANSMOG_LOOK_ROWS (7)

/**
 * lf_ui_transmog_install:
 * @ui: the UI manager
 * @session: the session
 * @error: return location for a #GError
 *
 * Builds both windows (hidden) and connects the HUD's words to the
 * session's #LfTransmog.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_ui_transmog_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_transmog_open_collections:
 * @ui: the UI manager
 *
 * Opens the collections window (anywhere), refreshed.
 *
 * Returns: %TRUE when it is open (%FALSE with transmog.enabled off)
 */
gboolean
lf_ui_transmog_open_collections(LfUiManager *ui);

/**
 * lf_ui_transmog_open:
 * @ui: the UI manager
 * @anywhere: skip the place check (a shopkeeper's counter, scripts)
 *
 * Opens the transmog window.  Without @anywhere it needs
 * lf_transmog_service_available(); a refusal says why on the HUD.
 *
 * Returns: %TRUE when it is open
 */
gboolean
lf_ui_transmog_open(
	LfUiManager *ui,
	gboolean     anywhere
);

/**
 * lf_ui_transmog_handle_action:
 * @ui: the UI manager
 * @action: an input action name
 *
 * "collections" and "transmog" open their window, or close it when open.
 *
 * Returns: %TRUE when @action was one of them
 */
gboolean
lf_ui_transmog_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_transmog_collections_set:
 * @ui: the UI manager
 * @slot: the slot to browse
 * @filter: which appearances to show
 *
 * Switches the collections window's slot and filter (scripts, tests).
 */
void
lf_ui_transmog_collections_set(
	LfUiManager         *ui,
	LfEquipSlot          slot,
	LfAppearanceFilter   filter
);

/**
 * lf_ui_transmog_collections_select:
 * @ui: the UI manager
 * @row: a row of the open collections window
 *
 * Picks the row: the paper doll previews it.
 *
 * Returns: %TRUE when the row held an appearance
 */
gboolean
lf_ui_transmog_collections_select(
	LfUiManager *ui,
	guint        row
);

/**
 * lf_ui_transmog_select_item:
 * @ui: the UI manager
 * @row: a row of the transmog window's item list
 *
 * Returns: %TRUE when the row held an item
 */
gboolean
lf_ui_transmog_select_item(
	LfUiManager *ui,
	guint        row
);

/**
 * lf_ui_transmog_select_look:
 * @ui: the UI manager
 * @row: a row of the transmog window's look list
 *
 * Returns: %TRUE when the row held a look
 */
gboolean
lf_ui_transmog_select_look(
	LfUiManager *ui,
	guint        row
);

/**
 * lf_ui_transmog_get_line:
 * @ui: the UI manager
 * @kind: %LF_UI_WINDOW_KIND_COLLECTIONS or %LF_UI_WINDOW_KIND_TRANSMOG
 * @part: what to read: "row", "item", "look", "count", "slot", "cost" or
 *   "message"
 * @row: the row for "row", "item" and "look"
 *
 * The text a window shows (for scripts, tests and window checks).
 *
 * Returns: (transfer none) (nullable): the text, %NULL when the window is
 *   closed or has none
 */
const gchar *
lf_ui_transmog_get_line(
	LfUiManager   *ui,
	LfUiWindowKind kind,
	const gchar   *part,
	guint          row
);

G_END_DECLS

#endif /* LF_UI_TRANSMOG_H */
