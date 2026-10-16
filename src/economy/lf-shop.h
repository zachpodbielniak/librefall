/*
 * lf-shop.h - one shop's stock, quality, repairs in progress
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.5 (m6-economy), porting Daggerfall
 * Unity's shop stocking (DaggerfallLoot.StockShopShelf, ItemHelper,
 * the per-building-type item groups of DaggerfallLootDataTables), the
 * trade window's buy and sell rules and the repair queue
 * (DaggerfallTradeWindow, ItemCollection repair times; MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop).  See
 * docs/economy/shops.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SHOP_H
#define LF_SHOP_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "items/lf-item.h"
#include "items/lf-item-collection.h"
#include "world/lf-building-directory.h"

G_BEGIN_DECLS

#define LF_TYPE_SHOP (lf_shop_get_type())

G_DECLARE_FINAL_TYPE(LfShop, lf_shop, LF, SHOP, GObject)

/**
 * LfShop:
 *
 * A shop (or a guild hall that trades): the building it is, its
 * quality, its stock (generated on the first visit of a day from the
 * building type and quality, Daggerfall Unity's shelves) and the
 * player's items left for repair.  #LfEconomy keeps the shops of the
 * town (lf_economy_get_shop()).
 */

/**
 * lf_shop_new:
 * @building: the shop's building (copied)
 *
 * Returns: (transfer full): the shop, without stock
 */
LfShop *
lf_shop_new(const LfBuildingInfo *building);

/**
 * lf_shop_get_building:
 * @self: an #LfShop
 *
 * Returns: (transfer none): the building
 */
const LfBuildingInfo *
lf_shop_get_building(LfShop *self);

/**
 * lf_shop_get_stock:
 * @self: an #LfShop
 * @session: the session (templates, loot generator, random source, the
 *   game day the stock was generated)
 *
 * The goods on sale, (re)stocked when the shop has none or a new day
 * began.
 *
 * Returns: (transfer none): the stock
 */
LfItemCollection *
lf_shop_get_stock(
	LfShop    *self,
	LfSession *session
);

/**
 * lf_shop_buy:
 * @self: an #LfShop
 * @session: the session (the player's gold and inventory)
 * @items: (element-type LfItem): items of the stock to buy
 * @error: return location for a #GError
 *
 * Pays the total price and moves the items to the player; emits
 * %LF_HOOK_ITEM_BOUGHT per item (fields "uid", "name", "price",
 * "building-key", "quality").
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED when the player
 *   lacks the gold or the shop is closed
 */
gboolean
lf_shop_buy(
	LfShop     *self,
	LfSession  *session,
	GPtrArray  *items,
	GError    **error
);

/**
 * lf_shop_sell:
 * @self: an #LfShop
 * @session: the session
 * @items: (element-type LfItem): items of the player to sell
 * @error: return location for a #GError
 *
 * Pays the player and takes the items (the shop's stock gains them);
 * emits %LF_HOOK_ITEM_SOLD per item.  Quest items and items the shop's
 * type does not buy are refused.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED with the reason
 */
gboolean
lf_shop_sell(
	LfShop     *self,
	LfSession  *session,
	GPtrArray  *items,
	GError    **error
);

/**
 * lf_shop_repair:
 * @self: an #LfShop
 * @session: the session
 * @item: a damaged item of the player
 * @error: return location for a #GError
 *
 * Pays the repair; the item stays with the shop for
 * lf_trade_get_repair_days() (at once with `controls.instant-repairs`;
 * magic items only with `controls.allow-magic-repairs`).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_shop_repair(
	LfShop     *self,
	LfSession  *session,
	LfItem     *item,
	GError    **error
);

/**
 * lf_shop_collect_repairs:
 * @self: an #LfShop
 * @session: the session
 *
 * Hands back the repaired items that are ready.
 *
 * Returns: the number of items handed back
 */
guint
lf_shop_collect_repairs(
	LfShop    *self,
	LfSession *session
);

/**
 * lf_shop_identify:
 * @self: an #LfShop
 * @session: the session
 * @item: an unidentified item of the player
 * @error: return location for a #GError
 *
 * Returns: %TRUE when paid and identified
 */
gboolean
lf_shop_identify(
	LfShop     *self,
	LfSession  *session,
	LfItem     *item,
	GError    **error
);

G_END_DECLS

#endif /* LF_SHOP_H */
