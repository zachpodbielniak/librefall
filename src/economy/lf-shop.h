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
 * lf_shop_get_quality:
 * @self: an #LfShop
 *
 * Returns: the shop's quality, 1 .. 20 (the building's)
 */
gint
lf_shop_get_quality(LfShop *self);

/**
 * lf_shop_is_open:
 * @self: an #LfShop
 * @session: (nullable): the session (clock, building directory)
 *
 * The building directory's opening rule when it knows the building,
 * otherwise Daggerfall Unity's opening hours of the building type
 * (data/tables/shops.yaml).  Without a session the shop is open.
 *
 * Returns: %TRUE while the shop trades
 */
gboolean
lf_shop_is_open(
	LfShop    *self,
	LfSession *session
);

/**
 * lf_shop_accepts:
 * @self: an #LfShop
 * @item: an item
 *
 * Whether the shop buys @item (DFU storeBuysItemType by building type;
 * guild halls buy enchanted items; never quest items, gold or letters of
 * credit).
 *
 * Returns: %TRUE when lf_shop_sell() would take it
 */
gboolean
lf_shop_accepts(
	LfShop *self,
	LfItem *item
);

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
 * magic items only with `controls.allow-magic-repairs`).  Worn items
 * and intact items are refused.  lf_shop_collect_repairs() hands
 * finished repairs back.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED with the reason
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
 * lf_shop_get_repairs:
 * @self: an #LfShop
 *
 * Returns: (transfer container) (element-type LfItem): the player's
 *   items left here for repair
 */
GPtrArray *
lf_shop_get_repairs(LfShop *self);

/**
 * lf_shop_get_repair_due:
 * @self: an #LfShop
 * @item: an item left for repair
 *
 * Returns: the classic game minute the repair is done, 0 when @item is
 *   not being repaired here
 */
guint32
lf_shop_get_repair_due(
	LfShop *self,
	LfItem *item
);

/**
 * lf_shop_take_back:
 * @self: an #LfShop
 * @session: the session
 * @item: an item left for repair
 * @error: return location for a #GError
 *
 * Hands an item back before its repair is done (DFU TakeItemFromRepair:
 * the repair was paid and is lost); a finished one comes back repaired.
 *
 * Returns: %TRUE when handed back; %LF_ERROR_NOT_FOUND when @item is
 *   not being repaired here
 */
gboolean
lf_shop_take_back(
	LfShop     *self,
	LfSession  *session,
	LfItem     *item,
	GError    **error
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

/**
 * lf_shop_steal:
 * @self: an #LfShop
 * @session: the session
 * @items: (element-type LfItem): items of the stock
 * @caught: (out) (optional): whether the shopkeeper noticed
 * @error: return location for a #GError
 *
 * Shoplifting (DFU DaggerfallTradeWindow.DoSteal): the chance of being
 * seen grows with the shop's quality, the basket's weight and count and
 * falls with Pickpocket (tallied).  Unseen, the items are the player's;
 * seen, they stay and the crime system records a witnessed theft.
 *
 * Returns: %TRUE when the attempt was made; %LF_ERROR_NOT_ALLOWED when
 *   an item is not on the shelves
 */
gboolean
lf_shop_steal(
	LfShop     *self,
	LfSession  *session,
	GPtrArray  *items,
	gboolean   *caught,
	GError    **error
);

/**
 * lf_shop_set_purse:
 * @self: an #LfShop
 * @purse: the gold the merchant may pay out, -1 for no limit
 *
 * The gaps unit (G2): a merchant with a purse (a caravan's, a pedlar's)
 * buys from the player only what it can pay (lf_shop_sell() refuses a
 * sale above it: "The merchant cannot afford that."); a sale takes the
 * price from the purse, a purchase adds it.  The town's shops have none.
 */
void
lf_shop_set_purse(
	LfShop *self,
	gint    purse
);

/**
 * lf_shop_get_purse:
 * @self: an #LfShop
 *
 * Returns: the merchant's gold, -1 without a purse
 */
gint
lf_shop_get_purse(LfShop *self);

G_END_DECLS

#endif /* LF_SHOP_H */
