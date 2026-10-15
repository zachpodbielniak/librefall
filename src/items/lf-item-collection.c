/*
 * lf-item-collection.c - an inventory or container's items
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.4's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

struct _LfItemCollection {
	GObject    parent_instance;

	GPtrArray *items;   /* LfItem (owned), newest last */
};

G_DEFINE_FINAL_TYPE(LfItemCollection, lf_item_collection, G_TYPE_OBJECT)

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_item_collection_finalize(GObject *object)
{
	g_ptr_array_unref(LF_ITEM_COLLECTION(object)->items);
	G_OBJECT_CLASS(lf_item_collection_parent_class)->finalize(object);
}

static void
lf_item_collection_class_init(LfItemCollectionClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_item_collection_finalize;

	/**
	 * LfItemCollection::changed:
	 * @collection: the collection
	 *
	 * Items were added, removed, merged or restored.
	 */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_item_collection_init(LfItemCollection *self)
{
	self->items = g_ptr_array_new_with_free_func(g_object_unref);
}

/* the container is the contract's; stacking (U3.4) comes on top */
LfItemCollection *
lf_item_collection_new(void)
{
	return (LfItemCollection *)g_object_new(LF_TYPE_ITEM_COLLECTION, NULL);
}

guint
lf_item_collection_get_count(LfItemCollection *self)
{
	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(self), 0);

	return self->items->len;
}

LfItem *
lf_item_collection_get_item(
	LfItemCollection *self,
	guint             index
){
	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(self), NULL);

	if (index >= self->items->len)
		return NULL;
	return (LfItem *)g_ptr_array_index(self->items, index);
}

LfItem *
lf_item_collection_find(
	LfItemCollection *self,
	guint64           uid
){
	guint i;

	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(self), NULL);

	for (i = 0; i < self->items->len; i++) {
		LfItem *item;

		item = (LfItem *)g_ptr_array_index(self->items, i);
		if (lf_item_get_uid(item) == uid)
			return item;
	}
	return NULL;
}

gboolean
lf_item_collection_contains(
	LfItemCollection *self,
	LfItem           *item
){
	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(self), FALSE);

	return g_ptr_array_find(self->items, item, NULL);
}

/* M3 contract stub: U3.4 implements it */
LfItem *
lf_item_collection_add(
	LfItemCollection *self,
	LfItem           *item
){
	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(self), NULL);
	(void)item;
	return NULL;
}

/* M3 contract stub: U3.4 implements it */
gboolean
lf_item_collection_remove(
	LfItemCollection *self,
	LfItem           *item
){
	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(self), FALSE);
	(void)item;
	return FALSE;
}

/* M3 contract stub: U3.4 implements it */
gboolean
lf_item_collection_transfer(
	LfItemCollection *self,
	LfItem           *item,
	LfItemCollection *destination
){
	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(self), FALSE);
	(void)item;
	(void)destination;
	return FALSE;
}

/* M3 contract stub: U3.4 implements it */
guint
lf_item_collection_transfer_all(
	LfItemCollection *self,
	LfItemCollection *destination
){
	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(self), 0);
	(void)destination;
	return 0;
}

/* M3 contract stub: U3.4 implements it */
void
lf_item_collection_clear(LfItemCollection *self)
{
	g_return_if_fail(LF_IS_ITEM_COLLECTION(self));
}

/* M3 contract stub: U3.4 implements it */
gdouble
lf_item_collection_get_weight(LfItemCollection *self)
{
	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(self), 0.0);
	return 0.0;
}

/* M3 contract stub: U3.4 implements it */
gint
lf_item_collection_count_gold(LfItemCollection *self)
{
	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(self), 0);
	return 0;
}

/* M3 contract stub: U3.4 implements it */
GVariant *
lf_item_collection_save_state(LfItemCollection *self)
{
	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(self), g_variant_ref_sink(g_variant_new("av", NULL)));
	return g_variant_ref_sink(g_variant_new("av", NULL));
}

/* M3 contract stub: U3.4 implements it */
gboolean
lf_item_collection_restore_state(
	LfItemCollection     *self,
	LfItemTemplateTable  *templates,
	GVariant             *state,
	GError              **error
){
	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(self), FALSE);
	(void)templates;
	(void)state;
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_item_collection_restore_state is not implemented yet (M3 unit U3.4)");
	return FALSE;
}
