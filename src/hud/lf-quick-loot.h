/*
 * lf-quick-loot.h - the quick-loot plaque's model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  Looking at a treasure pile or a body within reach
 * lists its items on a small plaque: one is selected, keys take it or
 * everything, the wheel cycles through the stack, without opening the
 * loot window.  See docs/ui/hud-pieces.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_QUICK_LOOT_H
#define LF_QUICK_LOOT_H

#include <glib-object.h>

#include "lf-types.h"
#include "items/lf-loot-system.h"

G_BEGIN_DECLS

/**
 * LF_QUICK_LOOT_ROWS:
 *
 * Items the plaque shows at once (the list scrolls with the selection).
 */
#define LF_QUICK_LOOT_ROWS (6)

#define LF_TYPE_QUICK_LOOT (lf_quick_loot_get_type())

G_DECLARE_FINAL_TYPE(LfQuickLoot, lf_quick_loot, LF, QUICK_LOOT, GObject)

/**
 * LfQuickLoot:
 *
 * The container the plaque shows (held while shown), its selection and
 * the taking, through the session's #LfLootSystem (so taking emits
 * %LF_HOOK_ITEM_PICKED_UP as the loot window does).  Showing another
 * container starts at its first item; showing the same one keeps the
 * selection.
 *
 * Signals: #LfQuickLoot::changed whenever the container, its contents or
 * the selection changed.
 */

/**
 * LfQuickLoot::changed:
 * @self: the plaque
 */

/**
 * lf_quick_loot_new:
 * @loot: (nullable): the loot system that takes items (none: the plaque
 *   only lists)
 *
 * Returns: (transfer full): a plaque showing nothing
 */
LfQuickLoot *
lf_quick_loot_new(LfLootSystem *loot);

/**
 * lf_quick_loot_set_container:
 * @self: an #LfQuickLoot
 * @container: (nullable): what the player looks at, %NULL for nothing
 */
void
lf_quick_loot_set_container(
	LfQuickLoot *self,
	LfContainer *container
);

/**
 * lf_quick_loot_get_container:
 * @self: an #LfQuickLoot
 *
 * Returns: (transfer none) (nullable): the container shown
 */
LfContainer *
lf_quick_loot_get_container(LfQuickLoot *self);

/**
 * lf_quick_loot_get_count:
 * @self: an #LfQuickLoot
 *
 * Returns: the items of the container shown
 */
guint
lf_quick_loot_get_count(LfQuickLoot *self);

/**
 * lf_quick_loot_get_item:
 * @self: an #LfQuickLoot
 * @index: 0 .. count - 1
 *
 * Returns: (transfer none) (nullable): the item (the plaque lists only
 *   what the loot filter does not hide; M21 U21.4)
 */
LfItem *
lf_quick_loot_get_item(
	LfQuickLoot *self,
	guint        index
);

/**
 * lf_quick_loot_describe_item:
 * @self: an #LfQuickLoot
 * @index: 0 .. count - 1
 *
 * Returns: (transfer full) (nullable): the row's text: the item's name
 *   (gold names its amount, "35 Gold Pieces"), a stack with its count
 *   ("Arrow (20)")
 */
gchar *
lf_quick_loot_describe_item(
	LfQuickLoot *self,
	guint        index
);

/**
 * lf_quick_loot_get_highlight:
 * @self: an #LfQuickLoot
 * @index: 0 .. count - 1
 * @out_rgb: (out) (array fixed-size=3): the row's highlight colour
 *
 * M21 (U21.4): the loot filter's highlight for an item.
 *
 * Returns: %TRUE when the item's rule has a colour (and @out_rgb is set)
 */
gboolean
lf_quick_loot_get_highlight(
	LfQuickLoot *self,
	guint        index,
	gfloat      *out_rgb
);

/**
 * lf_quick_loot_get_selected:
 * @self: an #LfQuickLoot
 *
 * Returns: the selected item, -1 when nothing is shown or it is empty
 */
gint
lf_quick_loot_get_selected(LfQuickLoot *self);

/**
 * lf_quick_loot_select:
 * @self: an #LfQuickLoot
 * @index: an item
 *
 * Returns: %TRUE when @index is an item
 */
gboolean
lf_quick_loot_select(
	LfQuickLoot *self,
	guint        index
);

/**
 * lf_quick_loot_cycle:
 * @self: an #LfQuickLoot
 * @steps: items to move down (negative: up); the selection wraps
 *
 * Returns: the selection after the call, -1 when there is nothing
 */
gint
lf_quick_loot_cycle(
	LfQuickLoot *self,
	gint         steps
);

/**
 * lf_quick_loot_get_first_row:
 * @self: an #LfQuickLoot
 *
 * Returns: the first item the plaque shows, so that the selection is
 *   among the %LF_QUICK_LOOT_ROWS rows
 */
guint
lf_quick_loot_get_first_row(LfQuickLoot *self);

/**
 * lf_quick_loot_take:
 * @self: an #LfQuickLoot
 *
 * Takes the selected item (lf_loot_system_take()); the selection stays
 * on the row (the next item moves up into it).  An emptied container is
 * no longer shown.
 *
 * Returns: %TRUE when an item was taken
 */
gboolean
lf_quick_loot_take(LfQuickLoot *self);

/**
 * lf_quick_loot_take_all:
 * @self: an #LfQuickLoot
 *
 * Returns: stacks taken (lf_loot_system_take_all())
 */
guint
lf_quick_loot_take_all(LfQuickLoot *self);

G_END_DECLS

#endif /* LF_QUICK_LOOT_H */
