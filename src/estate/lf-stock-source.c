/*
 * lf-stock-source.c - where a business's goods come from
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.5.  The #LfStockSource interface and the built-in
 * wholesale source.  See docs/economy/business.org.
 */

#include "librefall.h"
#include "estate/lf-estate-private.h"

G_DEFINE_ENUM_TYPE(LfBusinessKind, lf_business_kind,
	G_DEFINE_ENUM_VALUE(LF_BUSINESS_KIND_SHOP, "shop"),
	G_DEFINE_ENUM_VALUE(LF_BUSINESS_KIND_TAVERN, "tavern"),
	G_DEFINE_ENUM_VALUE(LF_BUSINESS_KIND_SMITHY, "smithy"),
	G_DEFINE_ENUM_VALUE(LF_BUSINESS_KIND_CARAVAN, "caravan"),
	G_DEFINE_ENUM_VALUE(LF_BUSINESS_KIND_ALCHEMIST, "alchemist"),
	G_DEFINE_ENUM_VALUE(LF_BUSINESS_KIND_BANK_BRANCH, "bank-branch"))

G_DEFINE_INTERFACE(LfStockSource, lf_stock_source, G_TYPE_OBJECT)

static void
lf_stock_source_default_init(LfStockSourceInterface *iface)
{
	(void)iface;
}

const gchar *
lf_stock_source_get_name(LfStockSource *self)
{
	LfStockSourceInterface *iface;

	g_return_val_if_fail(LF_IS_STOCK_SOURCE(self), NULL);

	iface = LF_STOCK_SOURCE_GET_IFACE(self);
	return iface->get_name != NULL ? iface->get_name(self) : G_OBJECT_TYPE_NAME(self);
}

gint
lf_stock_source_get_available(
	LfStockSource  *self,
	LfBusinessKind  kind
){
	LfStockSourceInterface *iface;

	g_return_val_if_fail(LF_IS_STOCK_SOURCE(self), 0);

	iface = LF_STOCK_SOURCE_GET_IFACE(self);
	return iface->get_available != NULL ? MAX(iface->get_available(self, kind), 0) : 0;
}

gint
lf_stock_source_take(
	LfStockSource  *self,
	LfBusinessKind  kind,
	gint            units,
	gint           *unit_cost,
	gint           *quality
){
	LfStockSourceInterface *iface;
	gint cost;
	gint q;
	gint taken;

	g_return_val_if_fail(LF_IS_STOCK_SOURCE(self), 0);

	cost = 0;
	q = 50;
	taken = 0;
	iface = LF_STOCK_SOURCE_GET_IFACE(self);
	units = MIN(units, lf_stock_source_get_available(self, kind));
	/* one call: CLAMP() evaluates its argument up to three times, and a
	 * source's take hands goods over */
	if (units > 0 && iface->take != NULL) {
		taken = iface->take(self, kind, units, &cost, &q);
		taken = CLAMP(taken, 0, units);
	}
	if (unit_cost != NULL)
		*unit_cost = MAX(cost, 0);
	if (quality != NULL)
		*quality = CLAMP(q, 1, 100);
	return taken;
}

/* --- the wholesale source --- */

struct _LfWholesaleStock {
	GObject  parent_instance;

	gint     index;
};

static void lf_wholesale_stock_iface_init(LfStockSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfWholesaleStock, lf_wholesale_stock, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_STOCK_SOURCE, lf_wholesale_stock_iface_init))

static const gchar *
wholesale_get_name(LfStockSource *self)
{
	(void)self;
	return "wholesale";
}

static gint
wholesale_get_available(
	LfStockSource  *self,
	LfBusinessKind  kind
){
	(void)self;
	/* a bank branch sells a service, not goods */
	return lf_estate_table_at("stock-per-sale", (guint)kind, 1) > 0 ? G_MAXINT : 0;
}

static gint
wholesale_take(
	LfStockSource  *self,
	LfBusinessKind  kind,
	gint            units,
	gint           *unit_cost,
	gint           *quality
){
	LfWholesaleStock *stock;

	stock = LF_WHOLESALE_STOCK(self);
	*unit_cost = MAX(1, lf_estate_table_at("unit-cost", (guint)kind, 1) * stock->index / 1000);
	*quality = 50;
	return units;
}

static void
lf_wholesale_stock_iface_init(LfStockSourceInterface *iface)
{
	iface->get_name = wholesale_get_name;
	iface->get_available = wholesale_get_available;
	iface->take = wholesale_take;
}

static void
lf_wholesale_stock_class_init(LfWholesaleStockClass *klass)
{
	(void)klass;
}

static void
lf_wholesale_stock_init(LfWholesaleStock *self)
{
	self->index = 1000;
}

LfWholesaleStock *
lf_wholesale_stock_new(void)
{
	return (LfWholesaleStock *)g_object_new(LF_TYPE_WHOLESALE_STOCK, NULL);
}

void
lf_wholesale_stock_set_index(
	LfWholesaleStock *self,
	gint              index
){
	g_return_if_fail(LF_IS_WHOLESALE_STOCK(self));
	self->index = MAX(index, 1);
}
