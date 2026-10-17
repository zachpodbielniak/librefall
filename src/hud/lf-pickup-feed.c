/*
 * lf-pickup-feed.c - the items and gold the player takes, in a corner
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  Keys of the LrgFeed: "gold" for currency, "item:NAME"
 * for items, so a second stack of the same arrows adds to the first
 * row while it shows.
 */

#include "librefall.h"

#include <libregnum.h>

struct _LfPickupFeed {
	GObject  parent_instance;

	LrgFeed *feed;   /* owned */
};

G_DEFINE_FINAL_TYPE(LfPickupFeed, lf_pickup_feed, G_TYPE_OBJECT)

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
on_feed_changed(
	LrgFeed  *feed,
	gpointer  user_data
){
	(void)feed;
	g_signal_emit(LF_PICKUP_FEED(user_data), signals[SIGNAL_CHANGED], 0);
}

static void
lf_pickup_feed_dispose(GObject *object)
{
	LfPickupFeed *self;

	self = LF_PICKUP_FEED(object);
	if (self->feed != NULL)
		g_signal_handlers_disconnect_by_data(self->feed, self);
	g_clear_object(&self->feed);
	G_OBJECT_CLASS(lf_pickup_feed_parent_class)->dispose(object);
}

static void
lf_pickup_feed_class_init(LfPickupFeedClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_pickup_feed_dispose;

	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                       0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_pickup_feed_init(LfPickupFeed *self)
{
	self->feed = lrg_feed_new(LF_PICKUP_FEED_ROWS, (gfloat)LF_PICKUP_FEED_SECONDS);
	g_signal_connect(self->feed, "changed", G_CALLBACK(on_feed_changed), self);
}

LfPickupFeed *
lf_pickup_feed_new(void)
{
	return (LfPickupFeed *)g_object_new(LF_TYPE_PICKUP_FEED, NULL);
}

gboolean
lf_pickup_feed_push(
	LfPickupFeed *self,
	const gchar  *name,
	gint64        count,
	LfItemGroup   group
){
	g_autofree gchar *key = NULL;

	g_return_val_if_fail(LF_IS_PICKUP_FEED(self), FALSE);

	if (group == LF_ITEM_GROUP_CURRENCY)
		return count > 0 && lrg_feed_push(self->feed, "gold", "gold", count) >= 0;
	if (name == NULL || *name == '\0')
		return FALSE;
	key = g_strconcat("item:", name, NULL);
	return lrg_feed_push(self->feed, key, name, MAX(count, (gint64)1)) >= 0;
}

void
lf_pickup_feed_update(
	LfPickupFeed *self,
	gdouble       delta
){
	g_return_if_fail(LF_IS_PICKUP_FEED(self));
	lrg_feed_update(self->feed, (gfloat)delta);
}

guint
lf_pickup_feed_get_count(LfPickupFeed *self)
{
	g_return_val_if_fail(LF_IS_PICKUP_FEED(self), 0);
	return lrg_feed_get_count(self->feed);
}

gchar *
lf_pickup_feed_get_line(
	LfPickupFeed *self,
	guint         index
){
	const gchar *label;
	gint64 count;

	g_return_val_if_fail(LF_IS_PICKUP_FEED(self), NULL);

	label = lrg_feed_get_label(self->feed, index);
	if (label == NULL)
		return NULL;
	count = lrg_feed_get_row_count(self->feed, index);
	if (g_strcmp0(lrg_feed_get_key(self->feed, index), "gold") == 0)
		return g_strdup_printf("+ %" G_GINT64_FORMAT " gold", count);
	if (count > 1)
		return g_strdup_printf("+ %s x %" G_GINT64_FORMAT, label, count);
	return g_strdup_printf("+ %s", label);
}

gfloat
lf_pickup_feed_get_alpha(
	LfPickupFeed *self,
	guint         index
){
	g_return_val_if_fail(LF_IS_PICKUP_FEED(self), 0.0f);
	return lrg_feed_get_alpha(self->feed, index);
}

void
lf_pickup_feed_clear(LfPickupFeed *self)
{
	g_return_if_fail(LF_IS_PICKUP_FEED(self));
	lrg_feed_clear(self->feed);
}
