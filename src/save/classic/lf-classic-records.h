/*
 * lf-classic-records.h - the character and item records of a classic save
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 U11.1.  Parsers for the SAVETREE.DAT records the importer needs:
 * the player character ("User", record type 3) and items ("Flat", 2).
 * Field layout ported from Daggerfall Unity's API/Save/CharacterRecord.cs
 * and ItemRecord.cs (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop); see docs/save/classic.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CLASSIC_RECORDS_H
#define LF_CLASSIC_RECORDS_H

#include <glib-object.h>
#include "lf-types.h"
#include "formats/lf-class-file.h"
#include "save/classic/lf-classic-save-tree.h"

G_BEGIN_DECLS

/**
 * LF_CLASSIC_CHARACTER_DATA_SIZE:
 *
 * Bytes of character record data (after the root) the parser needs:
 * up to the end of the 74-byte career at 0x230.
 */
#define LF_CLASSIC_CHARACTER_DATA_SIZE (0x230 + 74)

/**
 * LF_CLASSIC_ITEM_DATA_SIZE:
 *
 * Bytes of item record data the parser needs (name to the ten magic
 * effects).
 */
#define LF_CLASSIC_ITEM_DATA_SIZE (107)

/**
 * LF_CLASSIC_EQUIPPED_COUNT:
 *
 * Equipment slots a character record lists (record ids, 0 for empty).
 */
#define LF_CLASSIC_EQUIPPED_COUNT (27)

/**
 * LF_CLASSIC_RACE_VAMPIRE:
 *
 * The DFU race value (record race + 1) of a vampire; 10 is a werewolf,
 * 11 a wereboar.  The original race is then the record's second race.
 */
#define LF_CLASSIC_RACE_VAMPIRE (9)

/**
 * LfClassicCharacter:
 * @name: the character's name
 * @current_stats: the eight attributes as played (DFU working stats)
 * @base_stats: the eight attributes before effects
 * @female: the gender byte's low bit
 * @transportation_flags: 1 foot, 2 horse, 4 cart
 * @min_metal_to_hit: lowest weapon material that hurts the character
 * @race: DFU race (record value + 1): 1 Breton .. 8 Argonian, 9 vampire,
 *   10 werewolf, 11 wereboar
 * @race2: the original race (DFU value) of a transformed character
 * @armor_values: armour per body part
 * @skills_raised: skills raised this level (bits 0..34)
 * @starting_level_up_skill_sum: the skill sum the level began with
 * @base_health: maximum health (DFU imports this as the maximum)
 * @current_health: health
 * @max_health: the record's other maximum
 * @face_index: portrait
 * @level: level
 * @reflexes: #LfReflexes value
 * @gold: gold carried
 * @current_spell_points: magicka
 * @max_spell_points: maximum magicka
 * @reputation: commoners, merchants, scholars, nobility, underworld
 * @current_fatigue: fatigue (x64 units, as #LfEntity)
 * @skills: the 35 skills (#LfSkill order)
 * @skill_uses: skill use counters
 * @equipped: record ids of equipped items
 * @vampire_clan: vampire clan (transformed characters)
 * @biography_reaction_mod: biography reaction modifier
 * @resistances: fire, frost, disease and poison, shock, magicka
 * @player_house: building id of the house, 0 for none
 * @player_ship: the ship, 0 for none
 * @career_data: the 74-byte career record
 * @career: (nullable): the parsed career, %NULL when it did not parse
 *
 * The fields of a classic character record.
 */
typedef struct {
	gchar     *name;
	gint       current_stats[8];
	gint       base_stats[8];
	gboolean   female;
	guint      transportation_flags;
	guint      min_metal_to_hit;
	gint       race;
	gint       race2;
	gint       armor_values[7];
	guint64    skills_raised;
	gint       starting_level_up_skill_sum;
	gint       base_health;
	gint       current_health;
	gint       max_health;
	gint       face_index;
	gint       level;
	gint       reflexes;
	guint      gold;
	gint       current_spell_points;
	gint       max_spell_points;
	gint       reputation[5];
	gint       current_fatigue;
	gint       skills[35];
	gint       skill_uses[35];
	guint32    equipped[27];
	gint       vampire_clan;
	gint       biography_reaction_mod;
	gint       resistances[5];
	guint32    player_house;
	guint32    player_ship;
	guint8     career_data[74];
	LfCareer  *career;
} LfClassicCharacter;

GType lf_classic_character_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CLASSIC_CHARACTER (lf_classic_character_get_type())

/**
 * lf_classic_character_new_from_record:
 * @record: a %LF_CLASSIC_RECORD_CHARACTER record
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the character, or %NULL with
 *   %LF_ERROR_INVALID_DATA (wrong type, short record)
 */
LfClassicCharacter *
lf_classic_character_new_from_record(
	LfClassicRecord  *record,
	GError          **error
);

/**
 * lf_classic_character_copy:
 * @self: an #LfClassicCharacter
 *
 * Returns: (transfer full): a copy
 */
LfClassicCharacter *
lf_classic_character_copy(const LfClassicCharacter *self);

/**
 * lf_classic_character_free:
 * @self: (nullable): an #LfClassicCharacter
 */
void
lf_classic_character_free(LfClassicCharacter *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfClassicCharacter, lf_classic_character_free)

/**
 * lf_classic_character_is_transformed:
 * @self: an #LfClassicCharacter
 *
 * Returns: %TRUE for vampires, werewolves and wereboars
 */
gboolean
lf_classic_character_is_transformed(const LfClassicCharacter *self);

/**
 * lf_classic_character_strip_transformation:
 * @self: an #LfClassicCharacter
 *
 * DFU `CharacterRecord.StripTransformedRace`: a transformed character
 * gets its original race back (@race2) and loses the transformation's
 * attribute and skill bonuses (vampire: +20 to every attribute but
 * intelligence, unless the Anthotis clan, and +30 to six skills;
 * werebeast: +40 to strength, speed, agility, endurance and +30 to
 * seven skills).  Values never drop below 0.  Untransformed characters
 * are unchanged.
 *
 * Returns: the transformed race it had (DFU value), 0 when none
 */
gint
lf_classic_character_strip_transformation(LfClassicCharacter *self);

/**
 * LfClassicItem:
 * @record_id: the item's record id (equipment lists use it)
 * @name: the item's name as classic stored it
 * @group: #LfItemGroup value
 * @group_index: index in the group
 * @value: value in gold
 * @flags: item flags (0x1000: made by "Create Item")
 * @condition: current condition
 * @max_condition: maximum condition
 * @type_dependent: arrow stack size, potion recipe
 * @image1: inventory picture (archive << 7 | record)
 * @image2: world picture
 * @material: material (DFU `WeaponMaterialTypes` / `ArmorMaterialTypes`)
 * @color: dye colour
 * @weight: weight in quarter kilograms
 * @enchantment_points: enchantment points
 * @message: message number (books, letters)
 * @variants: picture variants
 * @magic_types: the ten enchantment types (-1 empty)
 * @magic_params: the ten enchantment parameters
 * @wagon: the item is in the wagon (container sprite index 4)
 * @time: the record root's time (expiry of created items)
 *
 * The fields of a classic item record.
 */
typedef struct {
	guint32   record_id;
	gchar    *name;
	gint      group;
	gint      group_index;
	guint32   value;
	guint     flags;
	gint      condition;
	gint      max_condition;
	guint     type_dependent;
	guint     image1;
	guint     image2;
	gint      material;
	gint      color;
	guint32   weight;
	guint     enchantment_points;
	guint     message;
	guint     variants;
	gint      magic_types[10];
	gint      magic_params[10];
	gboolean  wagon;
	guint32   time;
} LfClassicItem;

GType lf_classic_item_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CLASSIC_ITEM (lf_classic_item_get_type())

/**
 * lf_classic_item_new_from_record:
 * @record: a %LF_CLASSIC_RECORD_ITEM record
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the item, or %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
LfClassicItem *
lf_classic_item_new_from_record(
	LfClassicRecord  *record,
	GError          **error
);

/**
 * lf_classic_item_copy:
 * @self: an #LfClassicItem
 *
 * Returns: (transfer full): a copy
 */
LfClassicItem *
lf_classic_item_copy(const LfClassicItem *self);

/**
 * lf_classic_item_free:
 * @self: (nullable): an #LfClassicItem
 */
void
lf_classic_item_free(LfClassicItem *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfClassicItem, lf_classic_item_free)

/**
 * lf_classic_save_tree_get_inventory:
 * @tree: an #LfClassicSaveTree
 *
 * DFU `PlayerEntity.AssignItemsAndSpells`: the items below the
 * character record whose parent is a container (inventory, wagon),
 * minus items with an impossible picture (0 or 0xffff, hacked saves).
 * Items that do not parse are skipped.
 *
 * Returns: (transfer full) (element-type LfClassicItem): the items
 */
GPtrArray *
lf_classic_save_tree_get_inventory(LfClassicSaveTree *tree);

G_END_DECLS

#endif /* LF_CLASSIC_RECORDS_H */
