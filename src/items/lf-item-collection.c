/*
 * lf-item-collection.c - an inventory or container's items
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.4 (items).  Ports Daggerfall Unity's ItemCollection (MIT,
 * Copyright (c) 2009-2023 Daggerfall Workshop): ordered items, stacking
 * on add (FindExistingStack), Transfer, TransferAll, GetWeight.  Gold
 * pieces are currency stacks.  See docs/items/collections.org.
 */

#include "librefall.h"
#include "items/lf-items-private.h"

struct _LfItemCollection {
	GObject    parent_instance;

	GPtrArray *items;   /* LfItem (owned), newest last */
};

G_DEFINE_FINAL_TYPE(LfItemCollection, lf_item_collection, G_TYPE_OBJECT)

enum {
	SIGNAL_CHANGED,
	SIGNAL_ITEM_ADDED,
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

	/**
	 * LfItemCollection::item-added:
	 * @collection: the collection
	 * @item: the item that came in (when it merged into a stack, the
	 *   object that was offered, which the stack absorbed)
	 *
	 * An item came into the collection through lf_item_collection_add(),
	 * lf_item_collection_transfer() or lf_item_collection_transfer_all():
	 * looted, bought, rewarded, crafted or picked up alike.  Restoring a
	 * saved collection does not fire it (the owner scans instead).  Fires
	 * before #LfItemCollection::changed.
	 */
	signals[SIGNAL_ITEM_ADDED] = g_signal_new("item-added", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_ITEM);
}

static void
lf_item_collection_init(LfItemCollection *self)
{
	self->items = g_ptr_array_new_with_free_func(g_object_unref);
}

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

/* DFU FindExistingStack: the first stack @item merges into, or NULL */
static LfItem *
find_stack(
	LfItemCollection *self,
	LfItem           *item
){
	guint i;

	for (i = 0; i < self->items->len; i++) {
		LfItem *candidate;

		candidate = (LfItem *)g_ptr_array_index(self->items, i);
		if (lf_item_is_stackable_with(candidate, item))
			return candidate;
	}
	return NULL;
}

/*
 * add_quietly:
 * The body of lf_item_collection_add() without the signal: merges into
 * an existing stack (the added object is dropped) or appends.  An item
 * already in the collection, or another object with its uid, is not
 * added twice (DFU refuses duplicate uids).
 */
static LfItem *
add_quietly(
	LfItemCollection *self,
	LfItem           *item
){
	LfItem *stack;

	if (lf_item_collection_contains(self, item))
		return item;
	stack = find_stack(self, item);
	if (stack != NULL) {
		gint have;
		gint add;
		gint64 sum;

		have = lf_item_get_stack_count(stack);
		add = lf_item_get_stack_count(item);
		sum = (gint64)have + (gint64)add;
		/* A sum that fits merges and the added object is dropped. */
		if (sum <= (gint64)G_MAXINT) {
			lf_item_set_stack_count(stack, (gint)sum);
			return stack;
		}
		/* A gint sum past G_MAXINT wrapped, and set_stack_count() then
		 * stored 1, which destroyed both piles.  Fill this stack and
		 * keep the rest as its own stack.  A uid clash must change
		 * nothing: the remainder would be the appended object. */
		if (lf_item_collection_find(self, lf_item_get_uid(item)) != NULL) {
			g_warning("item collection: refusing a second item with uid %" G_GUINT64_FORMAT,
			          lf_item_get_uid(item));
			return NULL;
		}
		lf_item_set_stack_count(stack, G_MAXINT);
		lf_item_set_stack_count(item, (gint)(sum - (gint64)G_MAXINT));
		g_ptr_array_add(self->items, g_object_ref(item));
		return item;
	}
	if (lf_item_collection_find(self, lf_item_get_uid(item)) != NULL) {
		g_warning("item collection: refusing a second item with uid %" G_GUINT64_FORMAT,
		          lf_item_get_uid(item));
		return NULL;
	}
	g_ptr_array_add(self->items, g_object_ref(item));
	return item;
}

LfItem *
lf_item_collection_add(
	LfItemCollection *self,
	LfItem           *item
){
	LfItem *stack;
	gboolean had;

	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(self), NULL);
	g_return_val_if_fail(LF_IS_ITEM(item), NULL);

	had = lf_item_collection_contains(self, item);
	stack = add_quietly(self, item);
	if (stack != NULL && !had)
		g_signal_emit(self, signals[SIGNAL_ITEM_ADDED], 0, item);
	if (stack != NULL)
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	return stack;
}

gboolean
lf_item_collection_remove(
	LfItemCollection *self,
	LfItem           *item
){
	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	if (!g_ptr_array_remove(self->items, item))
		return FALSE;
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	return TRUE;
}

/* DFU ItemCollection.Transfer: remove here, add (and maybe merge) there */
gboolean
lf_item_collection_transfer(
	LfItemCollection *self,
	LfItem           *item,
	LfItemCollection *destination
){
	g_autoptr(LfItem) held = NULL;

	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(destination), FALSE);

	if (destination == self)
		return lf_item_collection_contains(self, item);
	if (!lf_item_collection_contains(self, item))
		return FALSE;

	/* keep the item alive between the two collections */
	held = (LfItem *)g_object_ref(item);
	g_ptr_array_remove(self->items, item);
	if (add_quietly(destination, held) == NULL) {
		/* a uid clash: put it back, nothing changed */
		g_ptr_array_add(self->items, g_object_ref(held));
		return FALSE;
	}
	g_signal_emit(destination, signals[SIGNAL_ITEM_ADDED], 0, held);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	g_signal_emit(destination, signals[SIGNAL_CHANGED], 0);
	return TRUE;
}

/* DFU ItemCollection.TransferAll, in order */
guint
lf_item_collection_transfer_all(
	LfItemCollection *self,
	LfItemCollection *destination
){
	g_autoptr(GPtrArray) moving = NULL;
	guint moved;
	guint i;

	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(self), 0);
	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(destination), 0);

	if (destination == self || self->items->len == 0)
		return 0;

	moving = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < self->items->len; i++)
		g_ptr_array_add(moving, g_object_ref(g_ptr_array_index(self->items, i)));

	moved = 0;
	for (i = 0; i < moving->len; i++) {
		LfItem *item;

		item = (LfItem *)g_ptr_array_index(moving, i);
		g_ptr_array_remove(self->items, item);
		if (add_quietly(destination, item) == NULL) {
			g_ptr_array_add(self->items, g_object_ref(item));
			continue;
		}
		g_signal_emit(destination, signals[SIGNAL_ITEM_ADDED], 0, item);
		moved++;
	}
	if (moved > 0) {
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
		g_signal_emit(destination, signals[SIGNAL_CHANGED], 0);
	}
	return moved;
}

void
lf_item_collection_clear(LfItemCollection *self)
{
	g_return_if_fail(LF_IS_ITEM_COLLECTION(self));

	if (self->items->len == 0)
		return;
	g_ptr_array_set_size(self->items, 0);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

/* DFU GetWeight: stack * effective unit weight */
gdouble
lf_item_collection_get_weight(LfItemCollection *self)
{
	gdouble weight;
	guint i;

	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(self), 0.0);

	weight = 0.0;
	for (i = 0; i < self->items->len; i++)
		weight += lf_item_get_weight((LfItem *)g_ptr_array_index(self->items, i));
	return weight;
}

/* the pieces of every gold stack (letters of credit are not gold) */
gint
lf_item_collection_count_gold(LfItemCollection *self)
{
	gint64 gold;
	guint i;

	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(self), 0);

	/* Two full stacks sum past a gint.  Report the ceiling rather than
	 * a wrapped negative total. */
	gold = 0;
	for (i = 0; i < self->items->len; i++) {
		LfItem *item;

		item = (LfItem *)g_ptr_array_index(self->items, i);
		if (lf_item_get_group(item) == LF_ITEM_GROUP_CURRENCY &&
		    lf_item_get_template_index(item) == LF_ITEM_TEMPLATE_GOLD)
			gold += lf_item_get_stack_count(item);
	}
	if (gold > (gint64)G_MAXINT)
		return G_MAXINT;
	return (gint)gold;
}

GVariant *
lf_item_collection_save_state(LfItemCollection *self)
{
	GVariantBuilder builder;
	guint i;

	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE("av"));
	for (i = 0; i < self->items->len; i++) {
		g_autoptr(GVariant) item = NULL;

		item = lf_item_save_state((LfItem *)g_ptr_array_index(self->items, i));
		g_variant_builder_add(&builder, "v", item);
	}
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * lf_item_collection_restore_state:
 * Builds every item first (no merging: saved stacks stay as they were,
 * as DFU's DeserializeItems), rejects duplicate uids, then swaps the
 * contents.
 */
gboolean
lf_item_collection_restore_state(
	LfItemCollection     *self,
	LfItemTemplateTable  *templates,
	GVariant             *state,
	GError              **error
){
	g_autoptr(GPtrArray) items = NULL;
	g_autoptr(GHashTable) uids = NULL;
	gsize n;
	gsize i;

	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE("av"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "item collection state: expected av, got %s",
		            g_variant_get_type_string(state));
		return FALSE;
	}

	items = g_ptr_array_new_with_free_func(g_object_unref);
	uids = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	n = g_variant_n_children(state);
	for (i = 0; i < n; i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) item_state = NULL;
		LfItem *item;
		guint64 uid;

		boxed = g_variant_get_child_value(state, i);
		item_state = g_variant_get_variant(boxed);
		item = lf_item_new_from_state(templates, item_state, error);
		if (item == NULL) {
			g_prefix_error(error, "item %" G_GSIZE_FORMAT ": ", i);
			return FALSE;
		}
		g_ptr_array_add(items, item);
		uid = lf_item_get_uid(item);
		if (g_hash_table_contains(uids, &uid)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "item collection state: uid %" G_GUINT64_FORMAT " twice", uid);
			return FALSE;
		}
		g_hash_table_add(uids, g_memdup2(&uid, sizeof(uid)));
	}

	/* --- apply --- */
	g_ptr_array_set_size(self->items, 0);
	for (i = 0; i < items->len; i++)
		g_ptr_array_add(self->items, g_object_ref(g_ptr_array_index(items, i)));
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	return TRUE;
}
