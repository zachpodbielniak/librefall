/*
 * lf-ui-item-tooltip.h - the hover tooltip of items in the windows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.3 (docs/items/tooltips.org).  With `ui.item-tooltips` on,
 * resting the pointer on an item shows a World of Warcraft style tooltip
 * (#LfItemTooltips builds the lines, an #LrgTooltipLayout sizes and
 * places them, an "ItemTooltip" frame at the tooltip strata draws them
 * through the skin).  A window makes a frame show one by binding an item
 * to it (lf_ui_item_tooltip_bind()) or a resolver for frames that hold
 * several items (the paper doll).  Holding the compare key
 * (lf_item_tooltips_set_compare_held()) shows what is worn beside it.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_ITEM_TOOLTIP_H
#define LF_UI_ITEM_TOOLTIP_H

#include <glib-object.h>
#include "lf-types.h"
#include "ui/lf-ui-frame.h"
#include "tooltip/lf-tooltip-provider.h"

G_BEGIN_DECLS

/**
 * LF_UI_ITEM_TOOLTIP_NAME:
 *
 * The global name of the overlay frame.
 */
#define LF_UI_ITEM_TOOLTIP_NAME "ItemTooltipOverlay"

#define LF_TYPE_UI_ITEM_TOOLTIP_FRAME (lf_ui_item_tooltip_frame_get_type())
G_DECLARE_FINAL_TYPE(LfUiItemTooltipFrame, lf_ui_item_tooltip_frame, LF, UI_ITEM_TOOLTIP_FRAME, LfUiFrame)

/**
 * LfUiItemResolver:
 * @frame: the bound frame
 * @x: the pointer, canvas units
 * @y: the pointer, canvas units
 * @out_source: (out): where the item is hovered
 * @user_data: (closure): the data given to lf_ui_item_tooltip_bind_resolver()
 *
 * Names the item under the pointer inside a frame that holds several.
 *
 * Returns: (transfer none) (nullable): the item, borrowed for the call
 */
typedef LfItem *(*LfUiItemResolver)(LfUiFrame       *frame,
                                    gfloat           x,
                                    gfloat           y,
                                    LfTooltipSource *out_source,
                                    gpointer         user_data);

/**
 * lf_ui_item_tooltip_install:
 * @ui: an #LfUiManager
 * @session: the session
 * @error: return location for a #GError
 *
 * Makes the overlay frame (always shown, drawing nothing without a tooltip) and updates it every frame.  Installed once
 * with the windows.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_ui_item_tooltip_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_item_tooltip_bind:
 * @frame: a mouse-enabled frame
 * @item: (transfer none): the item the frame shows (a reference is kept)
 * @source: where it is shown
 * @price_label: (nullable): "Buy Price", "Sell Price" ... for a shop's
 *   own price
 * @price: the shop's price in gold, negative to show the item's value
 *
 * Makes resting on @frame (or one of its children) show @item's tooltip.
 * Binding again replaces the earlier binding.
 */
void
lf_ui_item_tooltip_bind(
	LfUiFrame       *frame,
	LfItem          *item,
	LfTooltipSource  source,
	const gchar     *price_label,
	gint             price
);

/**
 * lf_ui_item_tooltip_bind_resolver:
 * @frame: a mouse-enabled frame
 * @resolver: (scope notified) (closure user_data) (destroy notify): names the item
 * @user_data: data for @resolver
 * @notify: (nullable): frees @user_data
 *
 * Makes resting on @frame show the tooltip of whatever @resolver names
 * at the pointer.
 */
void
lf_ui_item_tooltip_bind_resolver(
	LfUiFrame        *frame,
	LfUiItemResolver  resolver,
	gpointer          user_data,
	GDestroyNotify    notify
);

/**
 * lf_ui_item_tooltip_unbind:
 * @frame: a frame
 *
 * Forgets what the frame showed.
 */
void
lf_ui_item_tooltip_unbind(LfUiFrame *frame);

/**
 * lf_ui_item_tooltip_set_pointer:
 * @ui: an #LfUiManager
 * @x: the pointer, canvas units
 * @y: the pointer, canvas units
 *
 * The game reports the pointer (the mouse, or a pad's cursor) each frame.
 */
void
lf_ui_item_tooltip_set_pointer(
	LfUiManager *ui,
	gfloat       x,
	gfloat       y
);

/**
 * lf_ui_item_tooltip_update:
 * @ui: an #LfUiManager
 * @elapsed: seconds since the last update
 *
 * Follows the hover: builds, places and shows (or hides) the tooltip.
 * The overlay's update script calls it; tests call it directly.
 */
void
lf_ui_item_tooltip_update(
	LfUiManager *ui,
	gdouble      elapsed
);

/**
 * lf_ui_item_tooltip_get_shown:
 * @ui: an #LfUiManager
 * @out_count: (out) (optional): how many tooltips are up (the item's and
 *   up to two worn items')
 *
 * Returns: (transfer none) (nullable): the item whose tooltip is shown
 */
LfItem *
lf_ui_item_tooltip_get_shown(
	LfUiManager *ui,
	guint       *out_count
);

/**
 * lf_ui_item_tooltip_get_text:
 * @ui: an #LfUiManager
 * @index: 0 for the item's tooltip, 1 and 2 for the worn items'
 *
 * Returns: (transfer full) (nullable): the shown tooltip as plain text
 *   (lrg_tooltip_to_string()), %NULL when it is not shown
 */
gchar *
lf_ui_item_tooltip_get_text(
	LfUiManager *ui,
	guint        index
);

/**
 * lf_ui_item_tooltip_get_rect:
 * @ui: an #LfUiManager
 * @index: 0 for the item's tooltip, 1 and 2 for the worn items'
 * @out_rect: (out caller-allocates): where it is drawn, canvas units
 *
 * Returns: %TRUE when that tooltip is shown
 */
gboolean
lf_ui_item_tooltip_get_rect(
	LfUiManager *ui,
	guint        index,
	LfUiRect    *out_rect
);

G_END_DECLS

#endif /* LF_UI_ITEM_TOOLTIP_H */
