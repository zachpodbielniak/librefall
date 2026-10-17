/*
 * lf-mw-records.h - typed views of Morrowind records: races, body parts,
 * armour, clothing, weapons, creatures, NPCs
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MW_RECORDS_H
#define LF_MW_RECORDS_H

#include <glib-object.h>
#include "lf-types.h"
#include "mw/lf-mw-esm.h"

G_BEGIN_DECLS

/**
 * LfMwBodyPartKind:
 * @LF_MW_BODY_PART_KIND_SKIN: the race's own skin (heads, hands, ...)
 * @LF_MW_BODY_PART_KIND_CLOTHING: worn clothing
 * @LF_MW_BODY_PART_KIND_ARMOR: worn armour
 *
 * BYDT part type of a body part (BODY) record.
 */
typedef enum {
	LF_MW_BODY_PART_KIND_SKIN,
	LF_MW_BODY_PART_KIND_CLOTHING,
	LF_MW_BODY_PART_KIND_ARMOR
} LfMwBodyPartKind;

GType lf_mw_body_part_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MW_BODY_PART_KIND (lf_mw_body_part_kind_get_type())

/**
 * LfMwBodyPartIndex:
 * @LF_MW_BODY_PART_HEAD: head
 * @LF_MW_BODY_PART_HAIR: hair
 * @LF_MW_BODY_PART_NECK: neck
 * @LF_MW_BODY_PART_CHEST: chest
 * @LF_MW_BODY_PART_GROIN: groin
 * @LF_MW_BODY_PART_HAND: hand
 * @LF_MW_BODY_PART_WRIST: wrist
 * @LF_MW_BODY_PART_FOREARM: forearm
 * @LF_MW_BODY_PART_UPPER_ARM: upper arm
 * @LF_MW_BODY_PART_FOOT: foot
 * @LF_MW_BODY_PART_ANKLE: ankle
 * @LF_MW_BODY_PART_KNEE: knee
 * @LF_MW_BODY_PART_UPPER_LEG: upper leg
 * @LF_MW_BODY_PART_CLAVICLE: clavicle
 * @LF_MW_BODY_PART_TAIL: tail
 *
 * BYDT part of a body part record: which piece of the body its mesh is.
 */
typedef enum {
	LF_MW_BODY_PART_HEAD,
	LF_MW_BODY_PART_HAIR,
	LF_MW_BODY_PART_NECK,
	LF_MW_BODY_PART_CHEST,
	LF_MW_BODY_PART_GROIN,
	LF_MW_BODY_PART_HAND,
	LF_MW_BODY_PART_WRIST,
	LF_MW_BODY_PART_FOREARM,
	LF_MW_BODY_PART_UPPER_ARM,
	LF_MW_BODY_PART_FOOT,
	LF_MW_BODY_PART_ANKLE,
	LF_MW_BODY_PART_KNEE,
	LF_MW_BODY_PART_UPPER_LEG,
	LF_MW_BODY_PART_CLAVICLE,
	LF_MW_BODY_PART_TAIL
} LfMwBodyPartIndex;

GType lf_mw_body_part_index_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MW_BODY_PART_INDEX (lf_mw_body_part_index_get_type())

/**
 * LfMwPartSlot:
 * @LF_MW_PART_SLOT_HEAD: head
 * @LF_MW_PART_SLOT_HAIR: hair
 * @LF_MW_PART_SLOT_NECK: neck
 * @LF_MW_PART_SLOT_CUIRASS: cuirass (chest)
 * @LF_MW_PART_SLOT_GROIN: groin
 * @LF_MW_PART_SLOT_SKIRT: skirt
 * @LF_MW_PART_SLOT_RIGHT_HAND: right hand
 * @LF_MW_PART_SLOT_LEFT_HAND: left hand
 * @LF_MW_PART_SLOT_RIGHT_WRIST: right wrist
 * @LF_MW_PART_SLOT_LEFT_WRIST: left wrist
 * @LF_MW_PART_SLOT_SHIELD: shield
 * @LF_MW_PART_SLOT_RIGHT_FOREARM: right forearm
 * @LF_MW_PART_SLOT_LEFT_FOREARM: left forearm
 * @LF_MW_PART_SLOT_RIGHT_UPPER_ARM: right upper arm
 * @LF_MW_PART_SLOT_LEFT_UPPER_ARM: left upper arm
 * @LF_MW_PART_SLOT_RIGHT_FOOT: right foot
 * @LF_MW_PART_SLOT_LEFT_FOOT: left foot
 * @LF_MW_PART_SLOT_RIGHT_ANKLE: right ankle
 * @LF_MW_PART_SLOT_LEFT_ANKLE: left ankle
 * @LF_MW_PART_SLOT_RIGHT_KNEE: right knee
 * @LF_MW_PART_SLOT_LEFT_KNEE: left knee
 * @LF_MW_PART_SLOT_RIGHT_UPPER_LEG: right upper leg
 * @LF_MW_PART_SLOT_LEFT_UPPER_LEG: left upper leg
 * @LF_MW_PART_SLOT_RIGHT_PAULDRON: right pauldron
 * @LF_MW_PART_SLOT_LEFT_PAULDRON: left pauldron
 * @LF_MW_PART_SLOT_WEAPON: weapon
 * @LF_MW_PART_SLOT_TAIL: tail
 *
 * INDX of an armour or clothing record's body part list: the skeleton
 * slot a worn piece replaces.
 */
typedef enum {
	LF_MW_PART_SLOT_HEAD,
	LF_MW_PART_SLOT_HAIR,
	LF_MW_PART_SLOT_NECK,
	LF_MW_PART_SLOT_CUIRASS,
	LF_MW_PART_SLOT_GROIN,
	LF_MW_PART_SLOT_SKIRT,
	LF_MW_PART_SLOT_RIGHT_HAND,
	LF_MW_PART_SLOT_LEFT_HAND,
	LF_MW_PART_SLOT_RIGHT_WRIST,
	LF_MW_PART_SLOT_LEFT_WRIST,
	LF_MW_PART_SLOT_SHIELD,
	LF_MW_PART_SLOT_RIGHT_FOREARM,
	LF_MW_PART_SLOT_LEFT_FOREARM,
	LF_MW_PART_SLOT_RIGHT_UPPER_ARM,
	LF_MW_PART_SLOT_LEFT_UPPER_ARM,
	LF_MW_PART_SLOT_RIGHT_FOOT,
	LF_MW_PART_SLOT_LEFT_FOOT,
	LF_MW_PART_SLOT_RIGHT_ANKLE,
	LF_MW_PART_SLOT_LEFT_ANKLE,
	LF_MW_PART_SLOT_RIGHT_KNEE,
	LF_MW_PART_SLOT_LEFT_KNEE,
	LF_MW_PART_SLOT_RIGHT_UPPER_LEG,
	LF_MW_PART_SLOT_LEFT_UPPER_LEG,
	LF_MW_PART_SLOT_RIGHT_PAULDRON,
	LF_MW_PART_SLOT_LEFT_PAULDRON,
	LF_MW_PART_SLOT_WEAPON,
	LF_MW_PART_SLOT_TAIL
} LfMwPartSlot;

GType lf_mw_part_slot_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MW_PART_SLOT (lf_mw_part_slot_get_type())

/**
 * LF_MW_RACE_PLAYABLE:
 *
 * RADT flag: the race can be chosen at character creation.
 */
#define LF_MW_RACE_PLAYABLE (0x1u)

/**
 * LF_MW_RACE_BEAST:
 *
 * RADT flag: a beast race (digitigrade feet, no shoes or helmets).
 */
#define LF_MW_RACE_BEAST (0x2u)

/**
 * LF_MW_BODY_PART_FEMALE:
 *
 * BYDT flag: the part belongs to the female body.
 */
#define LF_MW_BODY_PART_FEMALE (0x1u)

/**
 * LF_MW_BODY_PART_NOT_PLAYABLE:
 *
 * BYDT flag: the part is not offered to the player.
 */
#define LF_MW_BODY_PART_NOT_PLAYABLE (0x2u)

/**
 * LF_MW_NPC_FEMALE:
 *
 * NPC_ FLAG bit: female.
 */
#define LF_MW_NPC_FEMALE (0x1u)

/**
 * LF_MW_NPC_ESSENTIAL:
 *
 * NPC_ FLAG bit: essential to the main quest.
 */
#define LF_MW_NPC_ESSENTIAL (0x2u)

/**
 * LF_MW_NPC_AUTOCALC:
 *
 * NPC_ FLAG bit: statistics are calculated from level and class (the
 * 12-byte NPDT form).
 */
#define LF_MW_NPC_AUTOCALC (0x10u)

/**
 * LfMwPartRef:
 * @slot: the skeleton slot the piece covers
 * @male: (nullable): BODY id worn by men
 * @female: (nullable): BODY id worn by women (%NULL: use @male)
 *
 * One INDX / BNAM / CNAM entry of armour and clothing.
 */
typedef struct {
	LfMwPartSlot  slot;
	gchar        *male;
	gchar        *female;
} LfMwPartRef;

/**
 * LfMwInventoryItem:
 * @count: how many (negative: restocking)
 * @id: the item's editor id
 *
 * One NPCO entry of a creature or NPC.
 */
typedef struct {
	gint   count;
	gchar *id;
} LfMwInventoryItem;

#define LF_TYPE_MW_RACE (lf_mw_race_get_type())

/**
 * LfMwRace:
 * @id: editor id
 * @name: (nullable): display name
 * @description: (nullable): description text
 * @skill_ids: RADT skill bonus skills (-1 for an unused slot)
 * @skill_bonuses: the matching bonuses
 * @attributes_male: base attributes for men (strength, intelligence,
 *   willpower, agility, speed, endurance, personality, luck)
 * @attributes_female: the same for women
 * @height_male: height scale for men
 * @height_female: height scale for women
 * @weight_male: weight scale for men
 * @weight_female: weight scale for women
 * @flags: %LF_MW_RACE_PLAYABLE, %LF_MW_RACE_BEAST
 * @spells: (array zero-terminated=1): NPCS racial spells and abilities
 *
 * A RACE record.  Reference-counted boxed type.
 */
typedef struct {
	gchar   *id;
	gchar   *name;
	gchar   *description;
	gint     skill_ids[7];
	gint     skill_bonuses[7];
	gint     attributes_male[8];
	gint     attributes_female[8];
	gfloat   height_male;
	gfloat   height_female;
	gfloat   weight_male;
	gfloat   weight_female;
	guint32  flags;
	GStrv    spells;
	/*< private >*/
	gint     ref_count;
} LfMwRace;

GType lf_mw_race_get_type(void) G_GNUC_CONST;

/**
 * lf_mw_race_new_from_record:
 * @record: a RACE record
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the race, or %NULL with
 *   %LF_ERROR_INVALID_DATA (wrong type, missing or short RADT)
 */
LfMwRace *
lf_mw_race_new_from_record(
	LfMwRecord  *record,
	GError     **error
);

/**
 * lf_mw_race_ref:
 * @self: an #LfMwRace
 *
 * Returns: (transfer full): @self
 */
LfMwRace *
lf_mw_race_ref(LfMwRace *self);

/**
 * lf_mw_race_unref:
 * @self: an #LfMwRace
 */
void
lf_mw_race_unref(LfMwRace *self);

#define LF_TYPE_MW_BODY_PART (lf_mw_body_part_get_type())

/**
 * LfMwBodyPart:
 * @id: editor id
 * @model: (nullable): the NIF under meshes/
 * @race: (nullable): FNAM race id
 * @part: which piece of the body
 * @vampire: whether this is the vampire variant
 * @flags: %LF_MW_BODY_PART_FEMALE, %LF_MW_BODY_PART_NOT_PLAYABLE
 * @kind: skin, clothing or armour
 *
 * A BODY record.  Reference-counted boxed type.
 */
typedef struct {
	gchar             *id;
	gchar             *model;
	gchar             *race;
	LfMwBodyPartIndex  part;
	gboolean           vampire;
	guint32            flags;
	LfMwBodyPartKind   kind;
	/*< private >*/
	gint               ref_count;
} LfMwBodyPart;

GType lf_mw_body_part_get_type(void) G_GNUC_CONST;

/**
 * lf_mw_body_part_new_from_record:
 * @record: a BODY record
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the body part, or %NULL
 */
LfMwBodyPart *
lf_mw_body_part_new_from_record(
	LfMwRecord  *record,
	GError     **error
);

/**
 * lf_mw_body_part_ref:
 * @self: an #LfMwBodyPart
 *
 * Returns: (transfer full): @self
 */
LfMwBodyPart *
lf_mw_body_part_ref(LfMwBodyPart *self);

/**
 * lf_mw_body_part_unref:
 * @self: an #LfMwBodyPart
 */
void
lf_mw_body_part_unref(LfMwBodyPart *self);

#define LF_TYPE_MW_ARMOR (lf_mw_armor_get_type())

/**
 * LfMwArmor:
 * @id: editor id
 * @name: (nullable): display name
 * @model: (nullable): the ground mesh under meshes/
 * @icon: (nullable): the inventory icon under icons/
 * @script: (nullable): attached script id
 * @enchantment: (nullable): ENAM enchantment id
 * @type: AODT type: 0 helmet, 1 cuirass, 2 left pauldron, 3 right
 *   pauldron, 4 greaves, 5 boots, 6 left gauntlet, 7 right gauntlet,
 *   8 shield, 9 left bracer, 10 right bracer
 * @weight: weight
 * @value: value in gold
 * @health: condition
 * @enchant_points: enchantment capacity
 * @armor_rating: base armour rating
 * @parts: (array length=n_parts): the body parts it puts on
 * @n_parts: number of @parts
 *
 * An ARMO record.  Reference-counted boxed type.
 */
typedef struct {
	gchar       *id;
	gchar       *name;
	gchar       *model;
	gchar       *icon;
	gchar       *script;
	gchar       *enchantment;
	gint         type;
	gfloat       weight;
	gint         value;
	gint         health;
	gint         enchant_points;
	gint         armor_rating;
	LfMwPartRef *parts;
	guint        n_parts;
	/*< private >*/
	gint         ref_count;
} LfMwArmor;

GType lf_mw_armor_get_type(void) G_GNUC_CONST;

/**
 * lf_mw_armor_new_from_record:
 * @record: an ARMO record
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the armour, or %NULL
 */
LfMwArmor *
lf_mw_armor_new_from_record(
	LfMwRecord  *record,
	GError     **error
);

/**
 * lf_mw_armor_ref:
 * @self: an #LfMwArmor
 *
 * Returns: (transfer full): @self
 */
LfMwArmor *
lf_mw_armor_ref(LfMwArmor *self);

/**
 * lf_mw_armor_unref:
 * @self: an #LfMwArmor
 */
void
lf_mw_armor_unref(LfMwArmor *self);

#define LF_TYPE_MW_CLOTHING (lf_mw_clothing_get_type())

/**
 * LfMwClothing:
 * @id: editor id
 * @name: (nullable): display name
 * @model: (nullable): the ground mesh
 * @icon: (nullable): the inventory icon
 * @script: (nullable): attached script id
 * @enchantment: (nullable): ENAM enchantment id
 * @type: CTDT type: 0 pants, 1 shoes, 2 shirt, 3 belt, 4 robe, 5 right
 *   glove, 6 left glove, 7 skirt, 8 ring, 9 amulet
 * @weight: weight
 * @value: value in gold
 * @enchant_points: enchantment capacity
 * @parts: (array length=n_parts): the body parts it puts on
 * @n_parts: number of @parts
 *
 * A CLOT record.  Reference-counted boxed type.
 */
typedef struct {
	gchar       *id;
	gchar       *name;
	gchar       *model;
	gchar       *icon;
	gchar       *script;
	gchar       *enchantment;
	gint         type;
	gfloat       weight;
	gint         value;
	gint         enchant_points;
	LfMwPartRef *parts;
	guint        n_parts;
	/*< private >*/
	gint         ref_count;
} LfMwClothing;

GType lf_mw_clothing_get_type(void) G_GNUC_CONST;

/**
 * lf_mw_clothing_new_from_record:
 * @record: a CLOT record
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the clothing, or %NULL
 */
LfMwClothing *
lf_mw_clothing_new_from_record(
	LfMwRecord  *record,
	GError     **error
);

/**
 * lf_mw_clothing_ref:
 * @self: an #LfMwClothing
 *
 * Returns: (transfer full): @self
 */
LfMwClothing *
lf_mw_clothing_ref(LfMwClothing *self);

/**
 * lf_mw_clothing_unref:
 * @self: an #LfMwClothing
 */
void
lf_mw_clothing_unref(LfMwClothing *self);

#define LF_TYPE_MW_WEAPON (lf_mw_weapon_get_type())

/**
 * LfMwWeapon:
 * @id: editor id
 * @name: (nullable): display name
 * @model: (nullable): the mesh
 * @icon: (nullable): the inventory icon
 * @script: (nullable): attached script id
 * @enchantment: (nullable): ENAM enchantment id
 * @type: WPDT type: 0 short blade, 1 long blade one hand, 2 long blade
 *   two hands, 3 blunt one hand, 4 blunt two hands close, 5 blunt two
 *   hands wide, 6 spear, 7 axe one hand, 8 axe two hands, 9 bow,
 *   10 crossbow, 11 thrown, 12 arrow, 13 bolt
 * @weight: weight
 * @value: value in gold
 * @health: condition
 * @speed: attack speed
 * @reach: reach
 * @enchant_points: enchantment capacity
 * @chop: chop damage, minimum and maximum
 * @slash: slash damage, minimum and maximum
 * @thrust: thrust damage, minimum and maximum
 * @flags: WPDT flags (1: ignores normal-weapon resistance, 2: silver)
 *
 * A WEAP record.  Reference-counted boxed type.
 */
typedef struct {
	gchar   *id;
	gchar   *name;
	gchar   *model;
	gchar   *icon;
	gchar   *script;
	gchar   *enchantment;
	gint     type;
	gfloat   weight;
	gint     value;
	gint     health;
	gfloat   speed;
	gfloat   reach;
	gint     enchant_points;
	gint     chop[2];
	gint     slash[2];
	gint     thrust[2];
	guint32  flags;
	/*< private >*/
	gint     ref_count;
} LfMwWeapon;

GType lf_mw_weapon_get_type(void) G_GNUC_CONST;

/**
 * lf_mw_weapon_new_from_record:
 * @record: a WEAP record
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the weapon, or %NULL
 */
LfMwWeapon *
lf_mw_weapon_new_from_record(
	LfMwRecord  *record,
	GError     **error
);

/**
 * lf_mw_weapon_ref:
 * @self: an #LfMwWeapon
 *
 * Returns: (transfer full): @self
 */
LfMwWeapon *
lf_mw_weapon_ref(LfMwWeapon *self);

/**
 * lf_mw_weapon_unref:
 * @self: an #LfMwWeapon
 */
void
lf_mw_weapon_unref(LfMwWeapon *self);

#define LF_TYPE_MW_CREATURE (lf_mw_creature_get_type())

/**
 * LfMwCreature:
 * @id: editor id
 * @name: (nullable): display name
 * @model: (nullable): the mesh (its animations live in x<model>.kf)
 * @script: (nullable): attached script id
 * @sound_gen: (nullable): CNAM sound generator creature id
 * @type: NPDT type: 0 creature, 1 daedra, 2 undead, 3 humanoid
 * @level: level
 * @attributes: the eight attributes
 * @health: health
 * @magicka: magicka
 * @fatigue: fatigue
 * @soul: soul size
 * @combat: combat skill
 * @magic: magic skill
 * @stealth: stealth skill
 * @attacks: three attacks, minimum and maximum each
 * @gold: gold carried
 * @flags: FLAG bits (biped, respawn, weapon and shield, ...)
 * @scale: XSCL scale (1.0 when absent)
 * @items: (array length=n_items): the NPCO inventory
 * @n_items: number of @items
 *
 * A CREA record.  Reference-counted boxed type.
 */
typedef struct {
	gchar             *id;
	gchar             *name;
	gchar             *model;
	gchar             *script;
	gchar             *sound_gen;
	gint               type;
	gint               level;
	gint               attributes[8];
	gint               health;
	gint               magicka;
	gint               fatigue;
	gint               soul;
	gint               combat;
	gint               magic;
	gint               stealth;
	gint               attacks[6];
	gint               gold;
	guint32            flags;
	gfloat             scale;
	LfMwInventoryItem *items;
	guint              n_items;
	/*< private >*/
	gint               ref_count;
} LfMwCreature;

GType lf_mw_creature_get_type(void) G_GNUC_CONST;

/**
 * lf_mw_creature_new_from_record:
 * @record: a CREA record
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the creature, or %NULL
 */
LfMwCreature *
lf_mw_creature_new_from_record(
	LfMwRecord  *record,
	GError     **error
);

/**
 * lf_mw_creature_ref:
 * @self: an #LfMwCreature
 *
 * Returns: (transfer full): @self
 */
LfMwCreature *
lf_mw_creature_ref(LfMwCreature *self);

/**
 * lf_mw_creature_unref:
 * @self: an #LfMwCreature
 */
void
lf_mw_creature_unref(LfMwCreature *self);

#define LF_TYPE_MW_NPC (lf_mw_npc_get_type())

/**
 * LfMwNpc:
 * @id: editor id
 * @name: (nullable): display name
 * @model: (nullable): a non-default skeleton mesh
 * @race: (nullable): RNAM race id
 * @class_id: (nullable): CNAM class id
 * @faction: (nullable): ANAM faction id
 * @head: (nullable): BNAM head body part id
 * @hair: (nullable): KNAM hair body part id
 * @script: (nullable): attached script id
 * @level: level
 * @autocalc: whether NPDT is the 12-byte autocalculated form (then
 *   @attributes, @skills, @health, @magicka and @fatigue are 0)
 * @attributes: the eight attributes
 * @skills: the 27 skills
 * @health: health
 * @magicka: magicka
 * @fatigue: fatigue
 * @disposition: disposition
 * @reputation: reputation
 * @rank: faction rank
 * @gold: gold carried
 * @flags: FLAG bits (%LF_MW_NPC_FEMALE, %LF_MW_NPC_ESSENTIAL,
 *   %LF_MW_NPC_AUTOCALC, ...)
 * @items: (array length=n_items): the NPCO inventory
 * @n_items: number of @items
 *
 * An NPC_ record: enough to dress a body (race, sex, head, hair, worn
 * items) and to show its statistics.  Reference-counted boxed type.
 */
typedef struct {
	gchar             *id;
	gchar             *name;
	gchar             *model;
	gchar             *race;
	gchar             *class_id;
	gchar             *faction;
	gchar             *head;
	gchar             *hair;
	gchar             *script;
	gint               level;
	gboolean           autocalc;
	gint               attributes[8];
	gint               skills[27];
	gint               health;
	gint               magicka;
	gint               fatigue;
	gint               disposition;
	gint               reputation;
	gint               rank;
	gint               gold;
	guint32            flags;
	LfMwInventoryItem *items;
	guint              n_items;
	/*< private >*/
	gint               ref_count;
} LfMwNpc;

GType lf_mw_npc_get_type(void) G_GNUC_CONST;

/**
 * lf_mw_npc_new_from_record:
 * @record: an NPC_ record
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the NPC, or %NULL
 */
LfMwNpc *
lf_mw_npc_new_from_record(
	LfMwRecord  *record,
	GError     **error
);

/**
 * lf_mw_npc_ref:
 * @self: an #LfMwNpc
 *
 * Returns: (transfer full): @self
 */
LfMwNpc *
lf_mw_npc_ref(LfMwNpc *self);

/**
 * lf_mw_npc_unref:
 * @self: an #LfMwNpc
 */
void
lf_mw_npc_unref(LfMwNpc *self);

/**
 * lf_mw_npc_is_female:
 * @self: an #LfMwNpc
 *
 * Returns: %TRUE when %LF_MW_NPC_FEMALE is set
 */
gboolean
lf_mw_npc_is_female(LfMwNpc *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMwRace, lf_mw_race_unref)
G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMwBodyPart, lf_mw_body_part_unref)
G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMwArmor, lf_mw_armor_unref)
G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMwClothing, lf_mw_clothing_unref)
G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMwWeapon, lf_mw_weapon_unref)
G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMwCreature, lf_mw_creature_unref)
G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMwNpc, lf_mw_npc_unref)

G_END_DECLS

#endif /* LF_MW_RECORDS_H */
