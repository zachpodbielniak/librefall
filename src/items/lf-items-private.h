/*
 * lf-items-private.h - internals shared by the item types (U3.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  The item types read the rules of
 * data/tables/item-groups.yaml through the template table, and the
 * constructors below take table data as a GVariant so the hermetic tests
 * (tests/test-items.c) can build item tables from synthetic templates
 * without a FALL.EXE or the table loader.  Every GVariant here follows
 * the YAML mapping of LfTables: mappings `a{sv}`, sequences `av`,
 * integers `x`, strings `s`.
 */

#ifndef LF_ITEMS_PRIVATE_H
#define LF_ITEMS_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * LfItemHands:
 * Which hands a weapon or shield needs (DFU ItemHands).
 */
typedef enum {
	LF_ITEM_HANDS_NONE,
	LF_ITEM_HANDS_EITHER,
	LF_ITEM_HANDS_BOTH,
	LF_ITEM_HANDS_LEFT_ONLY,
	LF_ITEM_HANDS_RIGHT_ONLY
} LfItemHands;

/*
 * LfItemMaterialRules:
 * The material multipliers of one weapon material (DFU ItemBuilder) and
 * the plate armor value of the same material.
 */
typedef struct {
	gint weight;
	gint value;
	gint condition;
	gint plate_armor;
} LfItemMaterialRules;

/* DFU material values the item code names */
#define LF_ITEM_MATERIAL_NONE     (-1)
#define LF_ITEM_MATERIAL_COUNT    (10)
#define LF_ITEM_ARMOR_LEATHER     (0x0000)
#define LF_ITEM_ARMOR_CHAIN       (0x0100)
#define LF_ITEM_ARMOR_CHAIN2      (0x0103)
#define LF_ITEM_ARMOR_PLATE_BASE  (0x0200)

/* DFU DyeColors values */
#define LF_ITEM_DYE_UNCHANGED     (18)
#define LF_ITEM_DYE_CLOTHING_COUNT (10)

/* template indices the item code names (DFU ItemEnums) */
#define LF_ITEM_TEMPLATE_GOLD      (276)
#define LF_ITEM_TEMPLATE_ARROW     (131)
#define LF_ITEM_TEMPLATE_SHORT_BOW (129)
#define LF_ITEM_TEMPLATE_LONG_BOW  (130)
#define LF_ITEM_TEMPLATE_CUIRASS   (102)
#define LF_ITEM_TEMPLATE_GAUNTLETS (103)
#define LF_ITEM_TEMPLATE_GREAVES   (104)
#define LF_ITEM_TEMPLATE_LEFT_PAULDRON  (105)
#define LF_ITEM_TEMPLATE_RIGHT_PAULDRON (106)
#define LF_ITEM_TEMPLATE_HELM      (107)
#define LF_ITEM_TEMPLATE_BOOTS     (108)
#define LF_ITEM_TEMPLATE_BOOK      (277)
#define LF_ITEM_TEMPLATE_GLASS_BOTTLE (83)

/* --- LfItemTemplateTable --- */

/*
 * lf_item_template_table_new_from_data:
 * @items: (nullable): the FALL.EXE the templates came from (kept)
 * @templates: the templates, indexed by their template index
 * @n_templates: number of templates
 * @data: the `data` node of the "item-groups" table
 * @error: LF_ERROR_INVALID_DATA when the layout does not fit
 *
 * The constructor behind lf_item_template_table_new().
 */
LfItemTemplateTable *
lf_item_template_table_new_from_data(
	LfItemsFile           *items,
	const LfItemTemplate  *templates,
	guint                  n_templates,
	GVariant              *data,
	GError               **error
);

/* the template count of the table */
guint
lf_item_template_table_get_count(LfItemTemplateTable *self);

/*
 * the equip rule of an item: first slot, second slot of a pair
 * (LF_EQUIP_SLOT_NONE when single) and hands; FALSE when it cannot be
 * equipped
 */
gboolean
lf_item_template_table_get_equip_rule(
	LfItemTemplateTable *self,
	LfItemGroup          group,
	gint                 group_index,
	LfEquipSlot         *out_slot,
	LfEquipSlot         *out_pair,
	LfItemHands         *out_hands
);

/*
 * M7 (enhancements.bow-left-hand-with-switching, Daggerfall Unity
 * BowLeftHandWithSwitching): bows (templates 129 and 130) take the left
 * hand only (LF_ITEM_HANDS_LEFT_ONLY) instead of both, so a one-handed
 * weapon stays in the right hand.  The session keeps it in step with its
 * configuration; it applies to everyone using the table, as DFU's
 * static ItemEquipTable rule does.
 */
void
lf_item_template_table_set_bow_left_hand(
	LfItemTemplateTable *self,
	gboolean             left_hand
);

/* whether bows take the left hand only (see above) */
gboolean
lf_item_template_table_get_bow_left_hand(LfItemTemplateTable *self);

/* the shield bonus and the LfBodyPart bit mask it covers; FALSE for non-shields */
gboolean
lf_item_template_table_get_shield(
	LfItemTemplateTable *self,
	gint                 template_index,
	gint                *out_armor,
	guint               *out_parts
);

/* TRUE when the item counts for armor values (armor group, shoes, boots) */
gboolean
lf_item_template_table_is_armor_piece(
	LfItemTemplateTable *self,
	LfItemGroup          group,
	gint                 template_index
);

/* material rules of weapon material @material (0 .. 9); FALSE outside */
gboolean
lf_item_template_table_get_material_rules(
	LfItemTemplateTable *self,
	gint                 material,
	LfItemMaterialRules *out_rules
);

/* armor value of leather and chain armor */
void
lf_item_template_table_get_soft_armor(
	LfItemTemplateTable *self,
	gint                *out_leather,
	gint                *out_chain
);

/* TRUE when the template's weight does not count against encumbrance */
gboolean
lf_item_template_table_has_no_encumbrance(
	LfItemTemplateTable *self,
	gint                 template_index
);

/* TRUE when the inventory shows the world texture instead of the player one */
gboolean
lf_item_template_table_uses_world_texture(
	LfItemTemplateTable *self,
	LfItemGroup          group,
	gint                 template_index
);

/* TRUE for cloaks (their first player texture record is the interior) */
gboolean
lf_item_template_table_is_cloak(
	LfItemTemplateTable *self,
	gint                 template_index
);

/* armor player texture archive for a gender, before body morphology */
gint
lf_item_template_table_get_armor_archive(
	LfItemTemplateTable *self,
	gboolean             female
);

/* offset added to weapon player archives for female characters */
gint
lf_item_template_table_get_weapon_female_offset(LfItemTemplateTable *self);

/* body morphology offset added to clothing and armor archives */
gint
lf_item_template_table_get_body_morphology(LfItemTemplateTable *self);

/* (transfer none) (nullable): the "starting-gear" node */
GVariant *
lf_item_template_table_get_starting_gear(LfItemTemplateTable *self);

/* --- table node helpers (shared with the loot generator) --- */

/* (transfer full) (nullable): member @key of the a{sv} @dict, unboxed */
GVariant *
lf_items_node_member(
	GVariant    *dict,
	const gchar *key
);

/* (transfer full) (nullable): element @index of the av @array, unboxed */
GVariant *
lf_items_node_element(
	GVariant *array,
	gsize     index
);

/* number of elements of an av, 0 for anything else */
gsize
lf_items_node_length(GVariant *array);

/* reads an integer node (any integer type) */
gboolean
lf_items_node_int(
	GVariant *node,
	gint64   *out
);

/* reads integer member @key of @dict */
gboolean
lf_items_node_member_int(
	GVariant    *dict,
	const gchar *key,
	gint64      *out
);

/* (transfer none) (nullable): the string of a string node */
const gchar *
lf_items_node_string(GVariant *node);

/* --- LfItem --- */

/*
 * lf_item_new_with_gender:
 * DFU ItemBuilder.CreateWeapon / CreateArmor / CreateMensClothing with
 * the player texture archive of @female (and the human body).
 */
LfItem *
lf_item_new_with_gender(
	LfItemTemplateTable  *templates,
	LfItemGroup           group,
	gint                  group_index,
	gint                  material,
	gboolean              female,
	GError              **error
);

/*
 * lf_item_new_custom:
 * M11 (U11.3): an item of a custom template (data/tables/custom-items.yaml),
 * built as its base template would be with its own numbers;
 * LF_ERROR_NOT_FOUND for a template that is not custom.
 */
LfItem *
lf_item_new_custom(
	LfItemTemplateTable  *templates,
	gint                  template_index,
	gint                  material,
	gboolean              female,
	GError              **error
);

/* the texture variant (dye/shape variants, DFU currentVariant) */
gint
lf_item_get_variant(LfItem *self);

/* DFU ItemBuilder.SetVariant (armor variants clamp by material family) */
void
lf_item_set_variant(
	LfItem *self,
	gint    variant
);

/* DFU ItemBuilder.RandomizeArmorVariant */
void
lf_item_randomize_armor_variant(
	LfItem   *self,
	LfRandom *random
);

/* the dye colour (DFU DyeColors value) */
gint
lf_item_get_dye(LfItem *self);

/* sets the dye colour */
void
lf_item_set_dye(
	LfItem *self,
	gint    dye
);

/* the book id / painting seed (DFU message) */
gint
lf_item_get_message(LfItem *self);

/* sets the book id / painting seed */
void
lf_item_set_message(
	LfItem *self,
	gint    message
);

/* sets the base value in gold (M7: a book's value is its file's price,
 * DFU ItemBuilder.CreateRandomBook); negative values become 0 */
void
lf_item_set_value(
	LfItem *self,
	gint    value
);

/* effective weight of one item (0 without encumbrance) */
gdouble
lf_item_get_unit_weight(LfItem *self);

/*
 * lf_item_set_unit_weight:
 * Sets the weight in kilograms of one item (M5, U5.2c: the Extra Weight
 * and Feather Weight enchantments change it when an item is enchanted;
 * saves keep it).  Negative or non-finite weights are refused.
 */
void
lf_item_set_unit_weight(
	LfItem  *self,
	gdouble  weight
);

/* --- LfLootGenerator --- */

/*
 * lf_loot_generator_new_from_data:
 * The constructor behind lf_loot_generator_new(), from the `data` node
 * of the "loot" table.
 */
LfLootGenerator *
lf_loot_generator_new_from_data(
	LfItemTemplateTable  *templates,
	GVariant             *data,
	GError              **error
);

/*
 * lf_loot_generator_generate_for_definition:
 * The body of lf_loot_generator_generate_for_enemy() for a definition
 * and entity kind: loot table, then (with @equipment) the humanoid
 * equipment DFU gives at spawn, then the map, potion and recipe
 * chances.  @definition may be NULL (no loot).
 */
void
lf_loot_generator_generate_for_definition(
	LfLootGenerator     *self,
	const LfMobileEnemy *definition,
	LfEntityKind         kind,
	gint                 player_level,
	LfRandom            *random,
	gboolean             equipment,
	LfItemCollection    *destination
);

/* the treasure pile icons: TEXTURE archive and a random record */
void
lf_loot_generator_pick_treasure_icon(
	LfLootGenerator *self,
	LfRandom        *random,
	gint            *out_archive,
	gint            *out_record
);

/* --- LfLootSystem --- */

/*
 * lf_loot_system_enter_space:
 * What the LfWorld::space-changed handler does: remember the containers
 * of the space left, then place the containers of @key (a previous
 * visit's, or treasure piles from @spawns rolled for @dungeon_type).
 */
void
lf_loot_system_enter_space(
	LfLootSystem       *self,
	const gchar        *key,
	const LfSceneSpawn *spawns,
	guint               n_spawns,
	gint                dungeon_type
);

/* (transfer none) (nullable): the key of the active space */
const gchar *
lf_loot_system_get_space_key(LfLootSystem *self);

/* --- M11 (U11.1): the gear part of an LfItem (lf-item-gear.c) --- */

/* one affix on an item */
typedef struct {
	LfAffixKind  kind;
	gchar       *id;
	gint         param;      /* LfAttribute / LfSkill, -1 none */
	gint         value;
	gchar       *source;     /* "roll", "curse", "gem:<id>", "legendary" */
} LfItemAffixRecord;

/* allocated on an item's first gear change; NULL means "never rolled" */
typedef struct {
	LfItemTier   tier;
	gint         item_level;
	GArray      *affixes;            /* LfItemAffixRecord */
	GPtrArray   *sockets;            /* gchar *, "" for an empty socket */
	gchar       *legendary;          /* nullable */
	gchar       *set_id;             /* nullable */
	gint         hone;
	gboolean     locked;
	gboolean     junk;
	gboolean     cursed;
	gboolean     has_base;           /* the values below were recorded */
	gint         base_value;
	gdouble      base_weight;
	gint         base_max_condition;
} LfItemGear;

/* the item's gear part, or NULL (transfer none) */
G_GNUC_INTERNAL LfItemGear *
lf_item_gear_peek(LfItem *self);

/* the item's gear part, made on first use (transfer none) */
G_GNUC_INTERNAL LfItemGear *
lf_item_gear_ensure(LfItem *self);

G_GNUC_INTERNAL void
lf_item_gear_free(LfItemGear *gear);

/* the "gear" dictionary of an item state (floating), NULL when none */
G_GNUC_INTERNAL GVariant *
lf_item_gear_save_state(LfItem *self);

/* reads the "gear" dictionary; everything is checked before it changes */
G_GNUC_INTERNAL gboolean
lf_item_gear_restore_state(
	LfItem    *self,
	GVariant  *gear,
	GError   **error
);

/* sets the item's own value / max condition (lf-item.c) */
G_GNUC_INTERNAL void
lf_item_set_max_condition_private(
	LfItem *self,
	gint    max_condition
);

G_END_DECLS

#endif /* LF_ITEMS_PRIVATE_H */
