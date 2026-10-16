/*
 * lf-shop.c - one shop's stock, quality, repairs in progress
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton: the shop, its building and an empty
 * stock are real; stocking and trading are stubs ("M6 contract stub:
 * U6.5 implements it").  U6.5 ports Daggerfall Unity's shop rules here
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop).
 */

#include "librefall.h"

struct _LfShop {
	GObject           parent_instance;

	LfBuildingInfo   *building;   /* owned */
	LfItemCollection *stock;      /* owned */
};

G_DEFINE_FINAL_TYPE(LfShop, lf_shop, G_TYPE_OBJECT)

static void
lf_shop_dispose(GObject *object)
{
	LfShop *self;

	self = LF_SHOP(object);
	g_clear_object(&self->stock);
	g_clear_pointer(&self->building, lf_building_info_free);
	G_OBJECT_CLASS(lf_shop_parent_class)->dispose(object);
}

static void
lf_shop_class_init(LfShopClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_shop_dispose;
}

static void
lf_shop_init(LfShop *self)
{
	self->stock = lf_item_collection_new();
}

LfShop *
lf_shop_new(const LfBuildingInfo *building)
{
	LfShop *self;

	g_return_val_if_fail(building != NULL, NULL);

	self = (LfShop *)g_object_new(LF_TYPE_SHOP, NULL);
	self->building = lf_building_info_copy(building);
	return self;
}

const LfBuildingInfo *
lf_shop_get_building(LfShop *self)
{
	g_return_val_if_fail(LF_IS_SHOP(self), NULL);

	return self->building;
}

/* M6 contract stub: U6.5 implements it (the empty stock) */
LfItemCollection *
lf_shop_get_stock(
	LfShop    *self,
	LfSession *session
){
	g_return_val_if_fail(LF_IS_SHOP(self), NULL);

	(void)session;
	return self->stock;
}

/* M6 contract stub: U6.5 implements it */
gboolean
lf_shop_buy(
	LfShop     *self,
	LfSession  *session,
	GPtrArray  *items,
	GError    **error
){
	g_return_val_if_fail(LF_IS_SHOP(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)session;
	(void)items;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_shop_buy: not implemented yet (U6.5)");
	return FALSE;
}

/* M6 contract stub: U6.5 implements it */
gboolean
lf_shop_sell(
	LfShop     *self,
	LfSession  *session,
	GPtrArray  *items,
	GError    **error
){
	g_return_val_if_fail(LF_IS_SHOP(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)session;
	(void)items;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_shop_sell: not implemented yet (U6.5)");
	return FALSE;
}

/* M6 contract stub: U6.5 implements it */
gboolean
lf_shop_repair(
	LfShop     *self,
	LfSession  *session,
	LfItem     *item,
	GError    **error
){
	g_return_val_if_fail(LF_IS_SHOP(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)session;
	(void)item;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_shop_repair: not implemented yet (U6.5)");
	return FALSE;
}

/* M6 contract stub: U6.5 implements it */
guint
lf_shop_collect_repairs(
	LfShop    *self,
	LfSession *session
){
	g_return_val_if_fail(LF_IS_SHOP(self), 0);

	(void)session;
	return 0;
}

/* M6 contract stub: U6.5 implements it */
gboolean
lf_shop_identify(
	LfShop     *self,
	LfSession  *session,
	LfItem     *item,
	GError    **error
){
	g_return_val_if_fail(LF_IS_SHOP(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)session;
	(void)item;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_shop_identify: not implemented yet (U6.5)");
	return FALSE;
}
