/*
 * lf-equipment-sets.h - named sets of equipped items
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.3.  An equipment set remembers what the character wore
 * when it was saved (every equipped item by its stable id and the slot
 * it was in) under a name; putting the set on equips those items again
 * (the ones still carried).  Sets go on action bars and in macros
 * (`/equipset Name`).  M11 extends the model (outfits, appearance).  See
 * docs/ui/action-bars.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_EQUIPMENT_SETS_H
#define LF_EQUIPMENT_SETS_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "entity/lf-entity.h"

G_BEGIN_DECLS

/**
 * LF_EQUIPMENT_SETS_MAX:
 *
 * Sets a character may keep.
 */
#define LF_EQUIPMENT_SETS_MAX (32)

/**
 * LF_EQUIPMENT_SET_NAME_MAX:
 *
 * Characters a set's name may have.
 */
#define LF_EQUIPMENT_SET_NAME_MAX (32)

/**
 * LfEquipmentSet:
 *
 * A reference-counted, immutable equipment set: its name, an icon name
 * (nullable; "spell:N" or a texture source) and the items it holds as
 * (slot, stable item id) pairs.
 */
typedef struct _LfEquipmentSet LfEquipmentSet;

GType lf_equipment_set_get_type(void) G_GNUC_CONST;
#define LF_TYPE_EQUIPMENT_SET (lf_equipment_set_get_type())

/**
 * lf_equipment_set_ref:
 * @set: an #LfEquipmentSet
 *
 * Returns: (transfer full): @set
 */
LfEquipmentSet *
lf_equipment_set_ref(LfEquipmentSet *set);

/**
 * lf_equipment_set_unref:
 * @set: (transfer full): an #LfEquipmentSet
 */
void
lf_equipment_set_unref(LfEquipmentSet *set);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfEquipmentSet, lf_equipment_set_unref)

/**
 * lf_equipment_set_get_name:
 * @set: an #LfEquipmentSet
 *
 * Returns: (transfer none): the name
 */
const gchar *
lf_equipment_set_get_name(const LfEquipmentSet *set);

/**
 * lf_equipment_set_get_icon:
 * @set: an #LfEquipmentSet
 *
 * Returns: (transfer none) (nullable): the icon name
 */
const gchar *
lf_equipment_set_get_icon(const LfEquipmentSet *set);

/**
 * lf_equipment_set_get_count:
 * @set: an #LfEquipmentSet
 *
 * Returns: the items the set holds
 */
guint
lf_equipment_set_get_count(const LfEquipmentSet *set);

/**
 * lf_equipment_set_get_item:
 * @set: an #LfEquipmentSet
 * @index: an item index
 * @out_slot: (out) (optional): the slot it was worn in
 *
 * Returns: the item's stable id, 0 when @index is out of range
 */
guint64
lf_equipment_set_get_item(
	const LfEquipmentSet *set,
	guint                 index,
	LfEquipSlot          *out_slot
);

#define LF_TYPE_EQUIPMENT_SETS (lf_equipment_sets_get_type())

G_DECLARE_FINAL_TYPE(LfEquipmentSets, lf_equipment_sets, LF, EQUIPMENT_SETS, GObject)

/**
 * LfEquipmentSets:
 *
 * A character's sets in the order they were made.  Names are compared
 * without case.  #LfEquipmentSets::changed fires after every change.
 */

/**
 * LfEquipmentSets::changed:
 * @self: the sets
 */

/**
 * lf_equipment_sets_new:
 *
 * Returns: (transfer full): no sets
 */
LfEquipmentSets *
lf_equipment_sets_new(void);

/**
 * lf_equipment_sets_get_count:
 * @self: an #LfEquipmentSets
 *
 * Returns: the sets
 */
guint
lf_equipment_sets_get_count(LfEquipmentSets *self);

/**
 * lf_equipment_sets_get_nth:
 * @self: an #LfEquipmentSets
 * @index: an index
 *
 * Returns: (transfer none) (nullable): the set
 */
LfEquipmentSet *
lf_equipment_sets_get_nth(
	LfEquipmentSets *self,
	guint            index
);

/**
 * lf_equipment_sets_find:
 * @self: an #LfEquipmentSets
 * @name: a set name (case-insensitive)
 *
 * Returns: (transfer none) (nullable): the set
 */
LfEquipmentSet *
lf_equipment_sets_find(
	LfEquipmentSets *self,
	const gchar     *name
);

/**
 * lf_equipment_sets_save_current:
 * @self: an #LfEquipmentSets
 * @entity: whose equipped items to remember (the player)
 * @name: the set's name (trimmed, 1 .. %LF_EQUIPMENT_SET_NAME_MAX
 *   characters); an existing set of that name is replaced
 * @icon: (nullable): an icon name
 * @error: return location for a #GError
 *
 * Returns: (transfer none) (nullable): the new set; %NULL with
 *   %LF_ERROR_INVALID_DATA for a bad name, %LF_ERROR_NOT_ALLOWED when
 *   %LF_EQUIPMENT_SETS_MAX sets exist and @name is new
 */
LfEquipmentSet *
lf_equipment_sets_save_current(
	LfEquipmentSets  *self,
	LfEntity         *entity,
	const gchar      *name,
	const gchar      *icon,
	GError          **error
);

/**
 * lf_equipment_sets_remove:
 * @self: an #LfEquipmentSets
 * @name: a set name
 *
 * Returns: %TRUE when it existed
 */
gboolean
lf_equipment_sets_remove(
	LfEquipmentSets *self,
	const gchar     *name
);

/**
 * lf_equipment_sets_rename:
 * @self: an #LfEquipmentSets
 * @name: a set name
 * @new_name: its new name (the rules of lf_equipment_sets_save_current())
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_FOUND without the set,
 *   %LF_ERROR_INVALID_DATA for a bad name or one another set has
 */
gboolean
lf_equipment_sets_rename(
	LfEquipmentSets  *self,
	const gchar      *name,
	const gchar      *new_name,
	GError          **error
);

/**
 * lf_equipment_sets_clear:
 * @self: an #LfEquipmentSets
 */
void
lf_equipment_sets_clear(LfEquipmentSets *self);

/**
 * lf_equipment_sets_equip:
 * @self: an #LfEquipmentSets
 * @name: a set name
 * @entity: who puts it on (the player)
 * @out_equipped: (out) (optional): items put on now
 * @out_missing: (out) (optional): items of the set no longer carried or
 *   that could not be worn
 * @error: return location for a #GError
 *
 * Puts on every item of the set the entity still carries and does not
 * wear yet (lf_equip_table_equip(); what they replace comes off).
 *
 * Returns: %TRUE when the set is found and at least one of its items is
 *   worn afterwards; %LF_ERROR_NOT_FOUND without the set,
 *   %LF_ERROR_NOT_ALLOWED when none of its items is carried
 */
gboolean
lf_equipment_sets_equip(
	LfEquipmentSets  *self,
	const gchar      *name,
	LfEntity         *entity,
	guint            *out_equipped,
	guint            *out_missing,
	GError          **error
);

/**
 * lf_equipment_sets_is_worn:
 * @self: an #LfEquipmentSets
 * @name: a set name
 * @entity: whose equipment to look at
 *
 * Returns: %TRUE when the set has items and every one of them is worn
 */
gboolean
lf_equipment_sets_is_worn(
	LfEquipmentSets *self,
	const gchar     *name,
	LfEntity        *entity
);

/**
 * lf_equipment_sets_count_carried:
 * @self: an #LfEquipmentSets
 * @name: a set name
 * @entity: whose items to look at
 *
 * Returns: items of the set the entity still carries
 */
guint
lf_equipment_sets_count_carried(
	LfEquipmentSets *self,
	const gchar     *name,
	LfEntity        *entity
);

/**
 * lf_equipment_sets_save_state:
 * @self: an #LfEquipmentSets
 *
 * Returns: (transfer full): an `a(ssa(it))` (name, icon, items as slot
 *   and stable id), the save section "equipment-sets"
 */
GVariant *
lf_equipment_sets_save_state(LfEquipmentSets *self);

/**
 * lf_equipment_sets_restore_state:
 * @self: an #LfEquipmentSets
 * @state: lf_equipment_sets_save_state()'s value
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA (another type, an
 *   empty or duplicate name, a bad slot) leaves @self unchanged
 */
gboolean
lf_equipment_sets_restore_state(
	LfEquipmentSets  *self,
	GVariant         *state,
	GError          **error
);

G_END_DECLS

#endif /* LF_EQUIPMENT_SETS_H */
