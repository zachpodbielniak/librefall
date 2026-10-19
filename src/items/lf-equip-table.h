/*
 * lf-equip-table.h - what an entity wears and wields
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.4 (items).  Ports Daggerfall
 * Unity's ItemEquipTable (MIT): slot choice for paired slots, two-handed
 * weapons, shields, armor values per body part.  See
 * docs/items/equipment.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_EQUIP_TABLE_H
#define LF_EQUIP_TABLE_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "items/lf-item.h"
#include "items/lf-item-collection.h"

G_BEGIN_DECLS

#define LF_TYPE_EQUIP_TABLE (lf_equip_table_get_type())

G_DECLARE_FINAL_TYPE(LfEquipTable, lf_equip_table, LF, EQUIP_TABLE, GObject)

/**
 * LfEquipTable:
 *
 * %LF_EQUIP_SLOT_COUNT slots holding items of the owner's
 * #LfItemCollection (equipped items stay in the collection, as in DFU).
 * Equipping a two-handed weapon frees the left hand; a shield or second
 * weapon frees a two-handed weapon; paired slots (rings, bracelets,
 * marks, crystals, amulets, bracers, cloaks) take the free one first.
 * #LfEquipTable::changed (slot) fires per change.
 */

/**
 * lf_equip_table_new:
 * @items: the owner's inventory (weak reference: the owner keeps both)
 *
 * Returns: (transfer full): an empty table
 */
LfEquipTable *
lf_equip_table_new(LfItemCollection *items);

/**
 * lf_equip_table_equip:
 * @self: an #LfEquipTable
 * @item: an item of the owner's collection
 * @out_unequipped: (out) (optional) (transfer container) (element-type LfItem):
 *   items taken off to make room
 *
 * Returns: the slot used, %LF_EQUIP_SLOT_NONE when @item cannot be
 *   equipped (or is not in the collection)
 */
LfEquipSlot
lf_equip_table_equip(
	LfEquipTable  *self,
	LfItem        *item,
	GPtrArray    **out_unequipped
);

/**
 * lf_equip_table_unequip:
 * @self: an #LfEquipTable
 * @item: an equipped item
 *
 * Returns: %TRUE when it was equipped
 */
gboolean
lf_equip_table_unequip(
	LfEquipTable *self,
	LfItem       *item
);

/**
 * lf_equip_table_force_unequip:
 * @self: an #LfEquipTable
 * @item: an equipped item
 *
 * lf_equip_table_unequip() that ignores a cursed piece's binding: for
 * effects that break, steal or destroy the item.
 *
 * Returns: %TRUE when it was equipped
 */
gboolean
lf_equip_table_force_unequip(
	LfEquipTable *self,
	LfItem       *item
);

/**
 * lf_equip_table_is_stuck:
 * @self: an #LfEquipTable
 * @item: (nullable): an item
 *
 * Returns: %TRUE when @item is worn, cursed and the table binds cursed
 *   pieces (lf_equip_table_set_binds_cursed()): it cannot be taken off,
 *   nor pushed out by another piece
 */
gboolean
lf_equip_table_is_stuck(
	LfEquipTable *self,
	LfItem       *item
);

/**
 * lf_equip_table_set_binds_cursed:
 * @self: an #LfEquipTable
 * @binds: whether cursed pieces stay on once worn
 *
 * The curses option (loot.curses-bind): lf_equip_table_unequip() refuses
 * a cursed piece and lf_equip_table_equip() will not push one out.
 */
void
lf_equip_table_set_binds_cursed(
	LfEquipTable *self,
	gboolean      binds
);

/**
 * lf_equip_table_get_binds_cursed:
 * @self: an #LfEquipTable
 *
 * Returns: whether cursed pieces bind
 */
gboolean
lf_equip_table_get_binds_cursed(LfEquipTable *self);

/**
 * lf_equip_table_get_item_for_body_part:
 * @self: an #LfEquipTable
 * @part: a body part
 *
 * Returns: (transfer none) (nullable): the armour piece worn on @part
 *   (the helm over the head, the cuirass over the chest ...), %NULL when
 *   the part is bare
 */
LfItem *
lf_equip_table_get_item_for_body_part(
	LfEquipTable *self,
	LfBodyPart    part
);

/**
 * lf_equip_table_get_item:
 * @self: an #LfEquipTable
 * @slot: a slot
 *
 * Returns: (transfer none) (nullable): the item in @slot
 */
LfItem *
lf_equip_table_get_item(
	LfEquipTable *self,
	LfEquipSlot   slot
);

/**
 * lf_equip_table_get_slot:
 * @self: an #LfEquipTable
 * @item: an item
 *
 * Returns: where @item is equipped, %LF_EQUIP_SLOT_NONE when it is not
 */
LfEquipSlot
lf_equip_table_get_slot(
	LfEquipTable *self,
	LfItem       *item
);

/**
 * lf_equip_table_clear:
 * @self: an #LfEquipTable
 */
void
lf_equip_table_clear(LfEquipTable *self);

/**
 * lf_equip_table_get_armor_values:
 * @self: an #LfEquipTable
 * @out_values: (out caller-allocates) (array fixed-size=7): armor value
 *   per #LfBodyPart (DFU `PlayerEntity.UpdateEquippedArmorValues`)
 */
void
lf_equip_table_get_armor_values(
	LfEquipTable *self,
	gint         *out_values
);

/**
 * lf_equip_table_save_state:
 * @self: an #LfEquipTable
 *
 * Returns: (transfer full): `at`: the uid in each slot, 0 for empty
 */
GVariant *
lf_equip_table_save_state(LfEquipTable *self);

/**
 * lf_equip_table_restore_state:
 * @self: an #LfEquipTable
 * @state: a state from lf_equip_table_save_state()
 * @error: return location for a #GError
 *
 * Restores by uid from the owner's collection (restore the collection
 * first).
 *
 * Returns: %TRUE on success; nothing changes on error
 */
gboolean
lf_equip_table_restore_state(
	LfEquipTable  *self,
	GVariant      *state,
	GError       **error
);

G_END_DECLS

#endif /* LF_EQUIP_TABLE_H */
