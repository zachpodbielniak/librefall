/*
 * lf-item-builder.h - random items and starting equipment
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.4 (items).  Ports the random item makers of Daggerfall Unity's
 * ItemBuilder and ItemHelper.AssignStartingGear (MIT, Copyright (c)
 * 2009-2023 Daggerfall Workshop).  See docs/items/items.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ITEM_BUILDER_H
#define LF_ITEM_BUILDER_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "items/lf-item.h"

G_BEGIN_DECLS

/**
 * lf_item_builder_create_weapon:
 * @templates: the template table
 * @template_index: a weapon template index (DFU `Weapons` value)
 * @material: a DFU `WeaponMaterialTypes` value (ignored for arrows)
 * @gender: whose hands draw it (female characters use the archive
 *   before the male one, as DFU)
 * @random: the random source (arrow stack size)
 * @error: return location for a #GError
 *
 * DFU `ItemBuilder.CreateWeapon`: arrows come in a random stack of
 * 1 .. 20 without material.
 *
 * Returns: (transfer full) (nullable): the weapon
 */
LfItem *
lf_item_builder_create_weapon(
	LfItemTemplateTable  *templates,
	gint                  template_index,
	gint                  material,
	LfMobileGender        gender,
	LfRandom             *random,
	GError              **error
);

/**
 * lf_item_builder_create_armor:
 * @templates: the template table
 * @template_index: an armor template index (DFU `Armor` value)
 * @material: a DFU `ArmorMaterialTypes` value
 * @gender: the wearer's gender (inventory images)
 * @random: the random source (shape variant)
 * @error: return location for a #GError
 *
 * DFU `ItemBuilder.CreateArmor` with a random variant.
 *
 * Returns: (transfer full) (nullable): the armor piece
 */
LfItem *
lf_item_builder_create_armor(
	LfItemTemplateTable  *templates,
	gint                  template_index,
	gint                  material,
	LfMobileGender        gender,
	LfRandom             *random,
	GError              **error
);

/**
 * lf_item_builder_create_random_weapon:
 * @templates: the template table
 * @player_level: the player's level (material)
 * @gender: the player's gender
 * @random: the random source
 *
 * DFU `ItemBuilder.CreateRandomWeapon`.
 *
 * Returns: (transfer full) (nullable): a weapon, %NULL when the table
 *   has no weapons
 */
LfItem *
lf_item_builder_create_random_weapon(
	LfItemTemplateTable *templates,
	gint                 player_level,
	LfMobileGender       gender,
	LfRandom            *random
);

/**
 * lf_item_builder_create_random_armor:
 * @templates: the template table
 * @player_level: the player's level (material)
 * @gender: the player's gender
 * @random: the random source
 *
 * DFU `ItemBuilder.CreateRandomArmor`.
 *
 * Returns: (transfer full) (nullable): an armor piece
 */
LfItem *
lf_item_builder_create_random_armor(
	LfItemTemplateTable *templates,
	gint                 player_level,
	LfMobileGender       gender,
	LfRandom            *random
);

/**
 * lf_item_builder_create_random_clothing:
 * @templates: the template table
 * @gender: men's clothing unless %LF_MOBILE_GENDER_FEMALE
 * @random: the random source
 *
 * DFU `ItemBuilder.CreateRandomClothing`: random piece, dye and variant.
 *
 * Returns: (transfer full) (nullable): a piece of clothing
 */
LfItem *
lf_item_builder_create_random_clothing(
	LfItemTemplateTable *templates,
	LfMobileGender       gender,
	LfRandom            *random
);

/**
 * lf_item_builder_create_random_from_group:
 * @templates: the template table
 * @group: an item group (gems, jewellery, religious items, drugs,
 *   ingredient groups ...)
 * @random: the random source
 *
 * DFU `CreateRandomGem`, `CreateRandomJewellery`,
 * `CreateRandomReligiousItem`, `CreateRandomDrug` and
 * `CreateRandomIngredient(group)`: a uniform pick in @group.
 *
 * Returns: (transfer full) (nullable): the item, %NULL for an empty group
 */
LfItem *
lf_item_builder_create_random_from_group(
	LfItemTemplateTable *templates,
	LfItemGroup          group,
	LfRandom            *random
);

/**
 * lf_item_builder_create_random_book:
 * @templates: the template table
 * @random: the random source
 *
 * DFU `ItemBuilder.CreateRandomBook` without its title: the book item
 * with a random cover variant.  Titles, texts and prices of
 * ARENA2/BOOKS arrive with the book reader; until then the book keeps
 * its template price.
 *
 * Returns: (transfer full) (nullable): a book
 */
LfItem *
lf_item_builder_create_random_book(
	LfItemTemplateTable *templates,
	LfRandom            *random
);

/**
 * lf_item_builder_assign_starting_gear:
 * @templates: the template table
 * @entity: the new character
 * @class_index: the class number (CLASSnn.CFG, 0 .. 17), or -1 for a
 *   custom class
 * @equip_weapon: also equip the starting weapon (DFU leaves it in the
 *   pack; librefall's quick start hands it to the player)
 * @random: the random source (shirt dye, trousers variant)
 * @error: return location for a #GError
 *
 * DFU `ItemHelper.AssignStartingGear`: a spellbook, a shirt and
 * trousers for the entity's gender (worn), the class's starting weapon
 * (the archer also gets a steel battle axe and 24 arrows; custom
 * classes an iron longsword) and 100 gold added to the entity's gold.
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA when the
 *   item-groups table has no starting gear or names missing templates
 *   (the entity is unchanged)
 */
gboolean
lf_item_builder_assign_starting_gear(
	LfItemTemplateTable  *templates,
	LfEntity             *entity,
	gint                  class_index,
	gboolean              equip_weapon,
	LfRandom             *random,
	GError              **error
);

G_END_DECLS

#endif /* LF_ITEM_BUILDER_H */
