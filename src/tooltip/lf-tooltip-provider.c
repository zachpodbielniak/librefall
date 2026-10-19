/*
 * lf-tooltip-provider.c - LfTooltipContext and the LfTooltipProvider interface
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "librefall.h"

G_DEFINE_ENUM_TYPE(LfTooltipSource, lf_tooltip_source,
	G_DEFINE_ENUM_VALUE(LF_TOOLTIP_SOURCE_OTHER, "other"),
	G_DEFINE_ENUM_VALUE(LF_TOOLTIP_SOURCE_INVENTORY, "inventory"),
	G_DEFINE_ENUM_VALUE(LF_TOOLTIP_SOURCE_PAPER_DOLL, "paper-doll"),
	G_DEFINE_ENUM_VALUE(LF_TOOLTIP_SOURCE_LOOT, "loot"),
	G_DEFINE_ENUM_VALUE(LF_TOOLTIP_SOURCE_SHOP_BUY, "shop-buy"),
	G_DEFINE_ENUM_VALUE(LF_TOOLTIP_SOURCE_SHOP_SELL, "shop-sell"),
	G_DEFINE_ENUM_VALUE(LF_TOOLTIP_SOURCE_BANK, "bank"),
	G_DEFINE_ENUM_VALUE(LF_TOOLTIP_SOURCE_ACTION_BAR, "action-bar"),
	G_DEFINE_ENUM_VALUE(LF_TOOLTIP_SOURCE_LINK, "link"),
	G_DEFINE_ENUM_VALUE(LF_TOOLTIP_SOURCE_MARKET, "market"),
	G_DEFINE_ENUM_VALUE(LF_TOOLTIP_SOURCE_TRADE, "trade"))

/* --- the context --- */

struct _LfTooltipContext {
	GObject          parent_instance;

	LfSession       *session;       /* borrowed, weak */
	LfItem          *item;
	LfItem          *compare_item;
	LfTooltipSource  source;
	gboolean         comparison;
	gchar           *price_label;
	gint             price;
};

G_DEFINE_FINAL_TYPE(LfTooltipContext, lf_tooltip_context, G_TYPE_OBJECT)

static void
lf_tooltip_context_finalize(GObject *object)
{
	LfTooltipContext *self;

	self = LF_TOOLTIP_CONTEXT(object);
	if (self->session != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
	g_clear_object(&self->item);
	g_clear_object(&self->compare_item);
	g_free(self->price_label);
	G_OBJECT_CLASS(lf_tooltip_context_parent_class)->finalize(object);
}

static void
lf_tooltip_context_class_init(LfTooltipContextClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_tooltip_context_finalize;
}

static void
lf_tooltip_context_init(LfTooltipContext *self)
{
	self->price = -1;
}

LfTooltipContext *
lf_tooltip_context_new(
	LfSession       *session,
	LfItem          *item,
	LfTooltipSource  source
){
	LfTooltipContext *self;

	g_return_val_if_fail(LF_IS_ITEM(item), NULL);
	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), NULL);

	self = (LfTooltipContext *)g_object_new(LF_TYPE_TOOLTIP_CONTEXT, NULL);
	self->session = session;
	if (session != NULL)
		g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	self->item = (LfItem *)g_object_ref(item);
	self->source = source;
	return self;
}

/* the session is held weakly: a context never keeps a game alive */
LfSession *
lf_tooltip_context_get_session(LfTooltipContext *self)
{
	g_return_val_if_fail(LF_IS_TOOLTIP_CONTEXT(self), NULL);
	return self->session;
}

LfItem *
lf_tooltip_context_get_item(LfTooltipContext *self)
{
	g_return_val_if_fail(LF_IS_TOOLTIP_CONTEXT(self), NULL);
	return self->item;
}

LfTooltipSource
lf_tooltip_context_get_source(LfTooltipContext *self)
{
	g_return_val_if_fail(LF_IS_TOOLTIP_CONTEXT(self), LF_TOOLTIP_SOURCE_OTHER);
	return self->source;
}

void
lf_tooltip_context_set_comparison(
	LfTooltipContext *self,
	gboolean          comparison
){
	g_return_if_fail(LF_IS_TOOLTIP_CONTEXT(self));
	self->comparison = comparison != FALSE;
}

gboolean
lf_tooltip_context_get_comparison(LfTooltipContext *self)
{
	g_return_val_if_fail(LF_IS_TOOLTIP_CONTEXT(self), FALSE);
	return self->comparison;
}

void
lf_tooltip_context_set_compare_item(
	LfTooltipContext *self,
	LfItem           *other
){
	g_return_if_fail(LF_IS_TOOLTIP_CONTEXT(self));
	g_return_if_fail(other == NULL || LF_IS_ITEM(other));
	g_set_object(&self->compare_item, other);
}

LfItem *
lf_tooltip_context_get_compare_item(LfTooltipContext *self)
{
	g_return_val_if_fail(LF_IS_TOOLTIP_CONTEXT(self), NULL);
	return self->compare_item;
}

void
lf_tooltip_context_set_price(
	LfTooltipContext *self,
	const gchar      *label,
	gint              gold
){
	g_return_if_fail(LF_IS_TOOLTIP_CONTEXT(self));
	g_free(self->price_label);
	self->price_label = g_strdup(label);
	self->price = gold;
}

gint
lf_tooltip_context_get_price(
	LfTooltipContext  *self,
	const gchar      **out_label
){
	g_return_val_if_fail(LF_IS_TOOLTIP_CONTEXT(self), -1);
	if (out_label != NULL)
		*out_label = self->price_label;
	return self->price;
}

/* --- the interface --- */

G_DEFINE_INTERFACE(LfTooltipProvider, lf_tooltip_provider, G_TYPE_OBJECT)

static void
lf_tooltip_provider_default_init(LfTooltipProviderInterface *iface)
{
	(void)iface;
}

const gchar *
lf_tooltip_provider_get_id(LfTooltipProvider *self)
{
	LfTooltipProviderInterface *iface;

	g_return_val_if_fail(LF_IS_TOOLTIP_PROVIDER(self), NULL);
	iface = LF_TOOLTIP_PROVIDER_GET_IFACE(self);
	return iface->get_id != NULL ? iface->get_id(self) : NULL;
}

gint
lf_tooltip_provider_get_priority(LfTooltipProvider *self)
{
	LfTooltipProviderInterface *iface;

	g_return_val_if_fail(LF_IS_TOOLTIP_PROVIDER(self), 0);
	iface = LF_TOOLTIP_PROVIDER_GET_IFACE(self);
	return iface->get_priority != NULL ? iface->get_priority(self) : 0;
}

void
lf_tooltip_provider_add_lines(
	LfTooltipProvider *self,
	LfTooltipContext  *context,
	LrgTooltip        *tooltip
){
	LfTooltipProviderInterface *iface;

	g_return_if_fail(LF_IS_TOOLTIP_PROVIDER(self));
	g_return_if_fail(LF_IS_TOOLTIP_CONTEXT(context));
	g_return_if_fail(LRG_IS_TOOLTIP(tooltip));
	iface = LF_TOOLTIP_PROVIDER_GET_IFACE(self);
	if (iface->add_lines != NULL)
		iface->add_lines(self, context, tooltip);
}
