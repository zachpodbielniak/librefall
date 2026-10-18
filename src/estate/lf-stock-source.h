/*
 * lf-stock-source.h - where a business's goods come from
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.5.  A business sells units of stock; #LfStockSource is
 * the extension point that supplies them.  The estate has one built-in
 * source, "wholesale" (#LfWholesaleStock: any amount, bought at the
 * region's wholesale cost); professions (U13.1) and mods add their own
 * (crafted goods: no cost, their quality) with
 * lf_businesses_add_stock_source().  See docs/economy/business.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_STOCK_SOURCE_H
#define LF_STOCK_SOURCE_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LfBusinessKind:
 * @LF_BUSINESS_KIND_SHOP: a shop (general goods)
 * @LF_BUSINESS_KIND_TAVERN: a tavern (food, drink, rooms)
 * @LF_BUSINESS_KIND_SMITHY: a smithy (arms, armour, repairs)
 * @LF_BUSINESS_KIND_CARAVAN: a caravan company (freight between towns)
 * @LF_BUSINESS_KIND_ALCHEMIST: an alchemist (potions, ingredients)
 * @LF_BUSINESS_KIND_BANK_BRANCH: a bank branch (loans and exchange: a
 *   service, no stock)
 *
 * What a business does.  Nicks "shop", "tavern", "smithy", "caravan",
 * "alchemist", "bank-branch".
 */
typedef enum {
	LF_BUSINESS_KIND_SHOP,
	LF_BUSINESS_KIND_TAVERN,
	LF_BUSINESS_KIND_SMITHY,
	LF_BUSINESS_KIND_CARAVAN,
	LF_BUSINESS_KIND_ALCHEMIST,
	LF_BUSINESS_KIND_BANK_BRANCH
} LfBusinessKind;

GType lf_business_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BUSINESS_KIND (lf_business_kind_get_type())

/**
 * LF_BUSINESS_KIND_COUNT:
 * The number of business kinds.
 */
#define LF_BUSINESS_KIND_COUNT (6)

#define LF_TYPE_STOCK_SOURCE (lf_stock_source_get_type())

G_DECLARE_INTERFACE(LfStockSource, lf_stock_source, LF, STOCK_SOURCE, GObject)

/**
 * LfStockSourceInterface:
 * @parent_iface: the parent interface
 * @get_name: the source's stable id ("wholesale", "crafted")
 * @get_available: how many units of stock for @kind it can hand over
 *   now (G_MAXINT for no limit)
 * @take: hands over up to @units units for @kind: the number handed
 *   over, the cost per unit the business pays (0 for the player's own
 *   goods) and their quality (1 .. 100; wholesale goods are 50)
 *
 * The goods of businesses.  @take is only called with @units at most
 * @get_available.
 */
struct _LfStockSourceInterface {
	GTypeInterface parent_iface;

	const gchar * (*get_name)      (LfStockSource  *self);
	gint          (*get_available) (LfStockSource  *self,
	                                LfBusinessKind  kind);
	gint          (*take)          (LfStockSource  *self,
	                                LfBusinessKind  kind,
	                                gint            units,
	                                gint           *unit_cost,
	                                gint           *quality);
};

/**
 * lf_stock_source_get_name:
 * @self: an #LfStockSource
 *
 * Returns: (transfer none): its id
 */
const gchar *
lf_stock_source_get_name(LfStockSource *self);

/**
 * lf_stock_source_get_available:
 * @self: an #LfStockSource
 * @kind: a business kind
 *
 * Returns: the units it can hand over now
 */
gint
lf_stock_source_get_available(
	LfStockSource  *self,
	LfBusinessKind  kind
);

/**
 * lf_stock_source_take:
 * @self: an #LfStockSource
 * @kind: a business kind
 * @units: the units wanted
 * @unit_cost: (out) (optional): the cost per unit
 * @quality: (out) (optional): their quality
 *
 * Returns: the units handed over (at most @units and the available)
 */
gint
lf_stock_source_take(
	LfStockSource  *self,
	LfBusinessKind  kind,
	gint            units,
	gint           *unit_cost,
	gint           *quality
);

#define LF_TYPE_WHOLESALE_STOCK (lf_wholesale_stock_get_type())

G_DECLARE_FINAL_TYPE(LfWholesaleStock, lf_wholesale_stock, LF, WHOLESALE_STOCK, GObject)

/**
 * LfWholesaleStock:
 *
 * The built-in "wholesale" source: any amount of any kind's goods at
 * `unit-cost` of data/tables/estate.yaml times the market index set
 * with lf_wholesale_stock_set_index(), quality 50.
 */

/**
 * lf_wholesale_stock_new:
 *
 * Returns: (transfer full): a wholesale source at index 1000
 */
LfWholesaleStock *
lf_wholesale_stock_new(void);

/**
 * lf_wholesale_stock_set_index:
 * @self: an #LfWholesaleStock
 * @index: the market index (per mille) its costs follow
 */
void
lf_wholesale_stock_set_index(
	LfWholesaleStock *self,
	gint              index
);

G_END_DECLS

#endif /* LF_STOCK_SOURCE_H */
