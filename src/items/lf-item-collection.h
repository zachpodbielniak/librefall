/*
 * lf-item-collection.h - an inventory or container's items
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.4 (items).  Ports Daggerfall
 * Unity's ItemCollection (MIT): ordered items, stacking on add,
 * transfers.  See docs/items/collections.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ITEM_COLLECTION_H
#define LF_ITEM_COLLECTION_H

#include <glib-object.h>

#include "lf-types.h"
#include "items/lf-item.h"

G_BEGIN_DECLS

#define LF_TYPE_ITEM_COLLECTION (lf_item_collection_get_type())

G_DECLARE_FINAL_TYPE(LfItemCollection, lf_item_collection, LF, ITEM_COLLECTION, GObject)

/**
 * LfItemCollection:
 *
 * An ordered set of items (newest last) that merges stackable items on
 * add.  Entities, containers and corpses each own one.
 * #LfItemCollection::changed fires after every modification; the owner
 * turns it into %LF_HOOK_INVENTORY_CHANGED.  #LfItemCollection::item-added
 * names each item that came in (M21: the appearance collection watches
 * the player's).
 */

/**
 * lf_item_collection_new:
 *
 * Returns: (transfer full): an empty collection
 */
LfItemCollection *
lf_item_collection_new(void);

/**
 * lf_item_collection_get_count:
 * @self: an #LfItemCollection
 *
 * Returns: number of stacks
 */
guint
lf_item_collection_get_count(LfItemCollection *self);

/**
 * lf_item_collection_get_item:
 * @self: an #LfItemCollection
 * @index: a stack index
 *
 * Returns: (transfer none) (nullable): the item
 */
LfItem *
lf_item_collection_get_item(
	LfItemCollection *self,
	guint             index
);

/**
 * lf_item_collection_find:
 * @self: an #LfItemCollection
 * @uid: an item uid
 *
 * Returns: (transfer none) (nullable): the item
 */
LfItem *
lf_item_collection_find(
	LfItemCollection *self,
	guint64           uid
);

/**
 * lf_item_collection_contains:
 * @self: an #LfItemCollection
 * @item: an item
 *
 * Returns: %TRUE when @item (that object) is in the collection
 */
gboolean
lf_item_collection_contains(
	LfItemCollection *self,
	LfItem           *item
);

/**
 * lf_item_collection_add:
 * @self: an #LfItemCollection
 * @item: an item; a reference is kept unless it merges into a stack
 *
 * A sum that fits in a gint merges and the added object is dropped.
 * A sum past %G_MAXINT fills the existing stack and keeps the remainder
 * as its own stack (the added object), so the extra pieces survive.
 *
 * Returns: (transfer none): the stack that now holds @item (@item
 *   itself, or the stack it merged into)
 */
LfItem *
lf_item_collection_add(
	LfItemCollection *self,
	LfItem           *item
);

/**
 * lf_item_collection_remove:
 * @self: an #LfItemCollection
 * @item: an item of the collection
 *
 * Returns: %TRUE when it was removed
 */
gboolean
lf_item_collection_remove(
	LfItemCollection *self,
	LfItem           *item
);

/**
 * lf_item_collection_transfer:
 * @self: the source collection
 * @item: an item of @self
 * @destination: the receiving collection
 *
 * Moves @item (merging into a stack there when possible).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_item_collection_transfer(
	LfItemCollection *self,
	LfItem           *item,
	LfItemCollection *destination
);

/**
 * lf_item_collection_transfer_all:
 * @self: the source collection
 * @destination: the receiving collection
 *
 * Returns: number of stacks moved
 */
guint
lf_item_collection_transfer_all(
	LfItemCollection *self,
	LfItemCollection *destination
);

/**
 * lf_item_collection_clear:
 * @self: an #LfItemCollection
 */
void
lf_item_collection_clear(LfItemCollection *self);

/**
 * lf_item_collection_get_weight:
 * @self: an #LfItemCollection
 *
 * Returns: total weight in kilograms
 */
gdouble
lf_item_collection_get_weight(LfItemCollection *self);

/**
 * lf_item_collection_count_gold:
 * @self: an #LfItemCollection
 *
 * Returns: gold pieces in currency stacks, at most %G_MAXINT
 */
gint
lf_item_collection_count_gold(LfItemCollection *self);

/**
 * lf_item_collection_save_state:
 * @self: an #LfItemCollection
 *
 * Returns: (transfer full): `av` of lf_item_save_state() in order
 */
GVariant *
lf_item_collection_save_state(LfItemCollection *self);

/**
 * lf_item_collection_restore_state:
 * @self: an #LfItemCollection
 * @templates: the template table
 * @state: a state from lf_item_collection_save_state()
 * @error: return location for a #GError
 *
 * Replaces the contents.
 *
 * Returns: %TRUE on success; nothing changes on error
 */
gboolean
lf_item_collection_restore_state(
	LfItemCollection     *self,
	LfItemTemplateTable  *templates,
	GVariant             *state,
	GError              **error
);

G_END_DECLS

#endif /* LF_ITEM_COLLECTION_H */
