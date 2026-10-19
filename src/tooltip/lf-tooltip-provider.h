/*
 * lf-tooltip-provider.h - the item tooltip extension point
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.3 (docs/items/tooltips.org, docs/mods/tooltips.org).
 * #LfTooltipProvider is the GInterface a section of an item tooltip
 * implements: the built-in sections (name, slot and kind, damage and
 * armour, ...) are providers, and so are a C or native mod's own
 * sections, ordered by priority by #LfItemTooltips.  #LfTooltipContext
 * describes the tooltip being built.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TOOLTIP_PROVIDER_H
#define LF_TOOLTIP_PROVIDER_H

#include <glib-object.h>
#include <libregnum.h>
#include "lf-types.h"
#include "items/lf-item.h"

G_BEGIN_DECLS

/**
 * LfTooltipSource:
 * @LF_TOOLTIP_SOURCE_OTHER: anywhere else
 * @LF_TOOLTIP_SOURCE_INVENTORY: the inventory's item list
 * @LF_TOOLTIP_SOURCE_PAPER_DOLL: an item worn on the paper doll or in an
 *   accessory slot
 * @LF_TOOLTIP_SOURCE_LOOT: the loot window's or a container's list
 * @LF_TOOLTIP_SOURCE_SHOP_BUY: a shop's stock (the price is a buy price)
 * @LF_TOOLTIP_SOURCE_SHOP_SELL: the player's goods in the trade window
 *   (the price is a sell price)
 * @LF_TOOLTIP_SOURCE_BANK: a bank window
 * @LF_TOOLTIP_SOURCE_ACTION_BAR: an item on an action bar
 * @LF_TOOLTIP_SOURCE_LINK: an item link (chat)
 * @LF_TOOLTIP_SOURCE_MARKET: an auction house's listing or mailbox, or
 *   the Sell tab's candidates (M18; the price is the listing's)
 * @LF_TOOLTIP_SOURCE_TRADE: a player trade's offered items (M18)
 *
 * Where the hovered item is shown; field "source" of
 * %LF_HOOK_ITEM_TOOLTIP.  Nicks: "other", "inventory", "paper-doll",
 * "loot", "shop-buy", "shop-sell", "bank", "action-bar", "link", "market"
 * and "trade" (the last two added by the M21 integration).
 */
typedef enum {
	LF_TOOLTIP_SOURCE_OTHER,
	LF_TOOLTIP_SOURCE_INVENTORY,
	LF_TOOLTIP_SOURCE_PAPER_DOLL,
	LF_TOOLTIP_SOURCE_LOOT,
	LF_TOOLTIP_SOURCE_SHOP_BUY,
	LF_TOOLTIP_SOURCE_SHOP_SELL,
	LF_TOOLTIP_SOURCE_BANK,
	LF_TOOLTIP_SOURCE_ACTION_BAR,
	LF_TOOLTIP_SOURCE_LINK,
	LF_TOOLTIP_SOURCE_MARKET,
	LF_TOOLTIP_SOURCE_TRADE
} LfTooltipSource;

GType lf_tooltip_source_get_type(void) G_GNUC_CONST;
#define LF_TYPE_TOOLTIP_SOURCE (lf_tooltip_source_get_type())

/* --- LfTooltipContext --- */

#define LF_TYPE_TOOLTIP_CONTEXT (lf_tooltip_context_get_type())
G_DECLARE_FINAL_TYPE(LfTooltipContext, lf_tooltip_context, LF, TOOLTIP_CONTEXT, GObject)

/**
 * lf_tooltip_context_new:
 * @session: (nullable): the session (the player's class and equipment,
 *   the gear table); %NULL for a bare tooltip (tools and tests)
 * @item: the item the tooltip describes
 * @source: where it is hovered
 *
 * Returns: (transfer full): a context; it holds a reference on @item
 */
LfTooltipContext *
lf_tooltip_context_new(
	LfSession       *session,
	LfItem          *item,
	LfTooltipSource  source
);

/**
 * lf_tooltip_context_get_session:
 * @self: an #LfTooltipContext
 *
 * Returns: (transfer none) (nullable): the session
 */
LfSession *
lf_tooltip_context_get_session(LfTooltipContext *self);

/**
 * lf_tooltip_context_get_item:
 * @self: an #LfTooltipContext
 *
 * Returns: (transfer none): the item described
 */
LfItem *
lf_tooltip_context_get_item(LfTooltipContext *self);

/**
 * lf_tooltip_context_get_source:
 * @self: an #LfTooltipContext
 *
 * Returns: where the item is hovered
 */
LfTooltipSource
lf_tooltip_context_get_source(LfTooltipContext *self);

/**
 * lf_tooltip_context_set_comparison:
 * @self: an #LfTooltipContext
 * @comparison: whether this tooltip is the one of the equipped item
 *   shown beside the hovered one ("Currently Equipped")
 */
void
lf_tooltip_context_set_comparison(
	LfTooltipContext *self,
	gboolean          comparison
);

/**
 * lf_tooltip_context_get_comparison:
 * @self: an #LfTooltipContext
 *
 * Returns: whether this tooltip is an equipped item's, shown beside the
 *   hovered one
 */
gboolean
lf_tooltip_context_get_comparison(LfTooltipContext *self);

/**
 * lf_tooltip_context_set_compare_item:
 * @self: an #LfTooltipContext
 * @other: (nullable): the equipped item the hovered one is compared
 *   with: the deltas section lists the differences
 */
void
lf_tooltip_context_set_compare_item(
	LfTooltipContext *self,
	LfItem           *other
);

/**
 * lf_tooltip_context_get_compare_item:
 * @self: an #LfTooltipContext
 *
 * Returns: (transfer none) (nullable): the item compared with
 */
LfItem *
lf_tooltip_context_get_compare_item(LfTooltipContext *self);

/**
 * lf_tooltip_context_set_price:
 * @self: an #LfTooltipContext
 * @label: (nullable): "Buy price", "Sell price" ...; %NULL for the
 *   default "Sell price" of the item's value
 * @gold: the price in gold; negative for the item's own value
 *
 * Lets a shop window show the price it will actually charge or pay.
 */
void
lf_tooltip_context_set_price(
	LfTooltipContext *self,
	const gchar      *label,
	gint              gold
);

/**
 * lf_tooltip_context_get_price:
 * @self: an #LfTooltipContext
 * @out_label: (out) (optional) (transfer none): the label
 *
 * Returns: the price in gold, negative when not overridden
 */
gint
lf_tooltip_context_get_price(
	LfTooltipContext  *self,
	const gchar      **out_label
);

/* --- LfTooltipProvider --- */

#define LF_TYPE_TOOLTIP_PROVIDER (lf_tooltip_provider_get_type())
G_DECLARE_INTERFACE(LfTooltipProvider, lf_tooltip_provider, LF, TOOLTIP_PROVIDER, GObject)

/**
 * LfTooltipProviderInterface:
 * @parent_iface: the parent interface
 * @get_id: the section's id: a stable name ("slot", "my-mod.price"); it
 *   is also the default id of the lines the provider adds, so scripts
 *   can find them
 * @get_priority: the section's place: lower comes first.  The built-in
 *   sections use 100, 200, ... (see lf_item_tooltips_get_provider_ids())
 * @add_lines: appends the section's lines to the tooltip (adds nothing
 *   when it has nothing to say); it must not keep @tooltip
 *
 * A section of an item tooltip.
 */
struct _LfTooltipProviderInterface {
	GTypeInterface parent_iface;

	const gchar *(*get_id)       (LfTooltipProvider *self);
	gint         (*get_priority) (LfTooltipProvider *self);
	void         (*add_lines)    (LfTooltipProvider *self,
	                              LfTooltipContext  *context,
	                              LrgTooltip        *tooltip);
};

/**
 * lf_tooltip_provider_get_id:
 * @self: an #LfTooltipProvider
 *
 * Returns: (transfer none): the section's id
 */
const gchar *
lf_tooltip_provider_get_id(LfTooltipProvider *self);

/**
 * lf_tooltip_provider_get_priority:
 * @self: an #LfTooltipProvider
 *
 * Returns: the section's priority, lower first
 */
gint
lf_tooltip_provider_get_priority(LfTooltipProvider *self);

/**
 * lf_tooltip_provider_add_lines: (skip)
 * @self: an #LfTooltipProvider
 * @context: the tooltip being built
 * @tooltip: the tooltip to append to
 *
 * Appends the section's lines.
 */
void
lf_tooltip_provider_add_lines(
	LfTooltipProvider *self,
	LfTooltipContext  *context,
	LrgTooltip        *tooltip
);

/**
 * LfTooltipSectionFunc: (skip)
 * @context: the tooltip being built
 * @tooltip: the tooltip to append to
 * @user_data: (closure): the data given with the section
 *
 * A section as a plain function (lf_item_tooltips_add_section()).
 */
typedef void (*LfTooltipSectionFunc)(LfTooltipContext *context,
                                     LrgTooltip       *tooltip,
                                     gpointer          user_data);

G_END_DECLS

#endif /* LF_TOOLTIP_PROVIDER_H */
