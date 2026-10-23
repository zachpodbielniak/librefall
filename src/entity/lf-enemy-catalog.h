/*
 * lf-enemy-catalog.h - enemy definitions: statistics table + careers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.3 (entities).  The numbers come
 * from data/tables/enemies.yaml (provenance: Daggerfall Unity's
 * EnemyBasics.cs, MIT) and data/tables/encounters.yaml (DFU
 * RandomEncounters); names and careers from the user's MONSTER.BSA and
 * CLASS*.CFG.  See docs/entity/enemies.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ENEMY_CATALOG_H
#define LF_ENEMY_CATALOG_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "formats/lf-class-file.h"
#include "formats/lf-monster-file.h"
#include "rules/lf-tables.h"

G_BEGIN_DECLS

/**
 * LF_MOBILE_ENEMY_MAX_FRAMES:
 *
 * Longest animation frame sequence an #LfMobileEnemy holds.
 */
#define LF_MOBILE_ENEMY_MAX_FRAMES (16)

/**
 * LF_MOBILE_ENEMY_HIT_FRAME:
 *
 * The value in an attack frame sequence that marks the moment the
 * attack hits (Daggerfall Unity's `-1` entries); it is not drawn.
 */
#define LF_MOBILE_ENEMY_HIT_FRAME (-1)

/**
 * LF_MOBILE_ENEMY_FIRST_CLASS_ID:
 *
 * Mobile id of the first humanoid enemy (Mage); class n is
 * `LF_MOBILE_ENEMY_FIRST_CLASS_ID + n`.
 */
#define LF_MOBILE_ENEMY_FIRST_CLASS_ID (128)

/**
 * LF_MOBILE_ENEMY_MAX_SPELLS:
 *
 * Most spell ids an #LfMobileEnemy's own spellbook holds.
 */
#define LF_MOBILE_ENEMY_MAX_SPELLS (16)

/**
 * LfMobileEnemy:
 * @id: mobile id (DFU `MobileTypes`: 0 rat .. 42 lamia, 128 mage .. 146
 *   city watch; mods add more, lf_mobile_enemy_id_is_class() tells
 *   their kind)
 * @behaviour: movement class
 * @affinity: grouping for resistances and attack modifiers
 * @gender: fixed gender, or unspecified (pick at random for humanoids)
 * @passive: not hostile until attacked (DFU `MobileReactions.Passive`)
 * @has_ranged_combat: DFU `MobileCombatFlags.Ranged`
 * @casts_spells: DFU `MobileCombatFlags.Spells` / `CastsMagic`
 * @male_texture: TEXTURE archive of the male (or only) sprite set
 * @female_texture: TEXTURE archive of the female sprite set
 * @corpse_texture_archive: corpse billboard archive
 * @corpse_texture_record: corpse billboard record
 * @female_corpse_texture_archive: female corpse archive (0: as male)
 * @female_corpse_texture_record: female corpse record
 * @has_idle: has an idle animation group
 * @has_ranged_attack1: has the RangedAttack1 group
 * @has_ranged_attack2: has the RangedAttack2 group
 * @can_open_doors: opens doors to pursue
 * @prefers_ranged: prefers ranged attacks and spells
 * @blood_index: blood splash record in TEXTURE.380
 * @move_sound: DAGGER.SND index of the moving sound (-1 none)
 * @bark_sound: DAGGER.SND index of the bark (-1 none)
 * @attack_sound: DAGGER.SND index of the attack (-1 none)
 * @sight_modifier: +/- sight range
 * @hearing_modifier: +/- hearing range
 * @min_metal_to_hit: minimum weapon material to hurt it (DFU
 *   `WeaponMaterialTypes`, -1 none)
 * @min_damage: first hit minimum damage
 * @max_damage: first hit maximum damage
 * @min_damage2: second hit minimum damage
 * @max_damage2: second hit maximum damage
 * @min_damage3: third hit minimum damage
 * @max_damage3: third hit maximum damage
 * @min_health: minimum health (monsters)
 * @max_health: maximum health (monsters)
 * @level: level (monsters; classes scale with the player)
 * @armor_value: armor value of every body part
 * @parry_sounds: misses against it play parry sounds
 * @map_chance: chance in percent to carry a map
 * @loot_table_key: loot table letter ("A" .. "U")
 * @weight: classic weight (knock-back)
 * @sees_through_invisibility: ignores invisibility effects
 * @no_shadow: casts no shadow
 * @glow_color: emitted light as 0xRRGGBBAA, 0 for none
 * @soul_points: enchantment points of its trapped soul
 * @attack_frames: primary attack frame sequences 1..5 concatenated:
 *   sequence n starts at `n * LF_MOBILE_ENEMY_MAX_FRAMES`
 * @n_attack_frames: length of each sequence (0 when absent)
 * @attack_chances: chance in percent of sequences 2..5 (index 0 unused)
 * @ranged_attack_frames: bow attack sequence
 * @n_ranged_attack_frames: its length
 * @has_spell_animation: has its own spell frames
 * @spell_frames: spell sequence
 * @n_spell_frames: its length
 * @has_seducer_transform1: has the crouch transform
 * @has_seducer_transform2: has the wings transform
 * @seducer_transform1_frames: crouch sequence
 * @n_seducer_transform1_frames: its length
 * @seducer_transform2_frames: wings sequence
 * @n_seducer_transform2_frames: its length
 * @team: infighting team
 * @has_enemy_group: @enemy_group is set (an enemy pack's `Group` column);
 *   %FALSE takes the classic group of the mobile id
 * @enemy_group: the #LfEnemyGroup (pacify spells, attack modifiers)
 * @has_language: @language is set (an enemy pack's `Language` column);
 *   %FALSE takes the classic language of the mobile id
 * @language: the #LfSkill that pacifies it, %LF_SKILL_NONE for none
 * @on_hit: what its hits do beside the damage (an enemy pack's `OnHit`
 *   code, data/tables/enemy-expansion.yaml `on-hit`); 0 takes the
 *   classic rule of the mobile id
 * @no_blood: bleeds no blood (an enemy pack's `NoBlood`): the
 *   bloodless splash, no blood decals
 * @has_spellbook: @spellbook (or @spellbook_class) replaces the classic
 *   spell list of the mobile id (an enemy pack's `Spellbook`)
 * @spellbook_class: casts the class enemies' spell sets by level
 * @spellbook: spell ids (SPELLS.STD and mods' SpellRecords.json)
 * @n_spellbook: their number
 * @equipment_id: the mobile id whose starting equipment rules it takes
 *   (an enemy pack's `EquipmentTable`), 0 for its own
 * @respawn_seconds: seconds after death its corpse gets back up (an
 *   enemy pack's corpse prefab), 0 never
 * @ash_texture_archive: corpse archive once burnt down for good
 * @ash_texture_record: its record
 * @skeletal: takes the skeletal warrior's weapon rule (half damage from
 *   edged weapons, double from silver): an enemy pack's `Skeletal`
 *   affinity
 *
 * One enemy definition (Daggerfall Unity's `MobileEnemy`).  Frame
 * sequences hold frame indices of the state's records with
 * %LF_MOBILE_ENEMY_HIT_FRAME where the attack lands.
 */
typedef struct {
	gint              id;
	LfMobileBehaviour behaviour;
	LfMobileAffinity  affinity;
	LfMobileGender    gender;
	gboolean          passive;
	gboolean          has_ranged_combat;
	gboolean          casts_spells;
	gint              male_texture;
	gint              female_texture;
	gint              corpse_texture_archive;
	gint              corpse_texture_record;
	gint              female_corpse_texture_archive;
	gint              female_corpse_texture_record;
	gboolean          has_idle;
	gboolean          has_ranged_attack1;
	gboolean          has_ranged_attack2;
	gboolean          can_open_doors;
	gboolean          prefers_ranged;
	gint              blood_index;
	gint              move_sound;
	gint              bark_sound;
	gint              attack_sound;
	gint              sight_modifier;
	gint              hearing_modifier;
	gint              min_metal_to_hit;
	gint              min_damage;
	gint              max_damage;
	gint              min_damage2;
	gint              max_damage2;
	gint              min_damage3;
	gint              max_damage3;
	gint              min_health;
	gint              max_health;
	gint              level;
	gint              armor_value;
	gboolean          parry_sounds;
	gint              map_chance;
	gchar            *loot_table_key;
	gint              weight;
	gboolean          sees_through_invisibility;
	gboolean          no_shadow;
	guint32           glow_color;
	gint              soul_points;
	gint              attack_frames[80];
	guint             n_attack_frames[5];
	gint              attack_chances[5];
	gint              ranged_attack_frames[16];
	guint             n_ranged_attack_frames;
	gboolean          has_spell_animation;
	gint              spell_frames[16];
	guint             n_spell_frames;
	gboolean          has_seducer_transform1;
	gboolean          has_seducer_transform2;
	gint              seducer_transform1_frames[16];
	guint             n_seducer_transform1_frames;
	gint              seducer_transform2_frames[16];
	guint             n_seducer_transform2_frames;
	LfMobileTeam      team;
	gboolean          has_enemy_group;
	gint              enemy_group;
	gboolean          has_language;
	gint              language;
	gint              on_hit;
	gboolean          no_blood;
	gboolean          has_spellbook;
	gboolean          spellbook_class;
	gint              spellbook[16];
	guint             n_spellbook;
	gint              equipment_id;
	gfloat            respawn_seconds;
	gint              ash_texture_archive;
	gint              ash_texture_record;
	gboolean          skeletal;
} LfMobileEnemy;

GType lf_mobile_enemy_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MOBILE_ENEMY (lf_mobile_enemy_get_type())

/**
 * lf_mobile_enemy_copy:
 * @self: a definition
 *
 * Returns: (transfer full): a deep copy
 */
LfMobileEnemy *
lf_mobile_enemy_copy(const LfMobileEnemy *self);

/**
 * lf_mobile_enemy_free:
 * @self: (transfer full): a definition
 */
void
lf_mobile_enemy_free(LfMobileEnemy *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMobileEnemy, lf_mobile_enemy_free)

/**
 * lf_mobile_enemy_get_equipment_id:
 * @self: a definition
 *
 * The mobile id whose starting equipment rules the enemy is armed by:
 * @self->equipment_id when an enemy pack's `EquipmentTable` named a
 * class, else its own id.
 *
 * Returns: a mobile id
 */
gint
lf_mobile_enemy_get_equipment_id(const LfMobileEnemy *self);

#define LF_TYPE_ENEMY_CATALOG (lf_enemy_catalog_get_type())

G_DECLARE_FINAL_TYPE(LfEnemyCatalog, lf_enemy_catalog, LF, ENEMY_CATALOG, GObject)

/**
 * LfEnemyCatalog:
 *
 * Every enemy definition the game knows, with its career: monsters
 * (ids < 128) take theirs from MONSTER.BSA, humanoids (128 ..) from the
 * class careers.  Also the random encounter lists per dungeon type.
 * The session builds one when the data allows (lf_session_get_enemies()).
 */

/**
 * lf_enemy_catalog_new:
 * @tables: the tables holding "enemies" and "encounters"
 * @monsters: (nullable): MONSTER.BSA
 * @classes: (nullable) (element-type LfCareer): class careers from
 *   lf_class_file_load_classes()
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the catalog, or %NULL with
 *   %LF_ERROR_INVALID_DATA (a malformed table) or %LF_ERROR_NOT_FOUND
 *   (no "enemies" table)
 */
LfEnemyCatalog *
lf_enemy_catalog_new(
	LfTables       *tables,
	LfMonsterFile  *monsters,
	GPtrArray      *classes,
	GError        **error
);

/**
 * lf_enemy_catalog_new_from_data:
 * @enemies: the `data` node of an "enemies" table: an `a{sv}` with
 *   "enemies", a sequence of rows (see data/tables/enemies.yaml)
 * @encounters: (nullable): the `data` node of an "encounters" table:
 *   an `a{sv}` with "tables" (a sequence of mobile id sequences) and
 *   "underwater-table" (the index of the water list); %NULL gives no
 *   random encounters
 * @monsters: (nullable): MONSTER.BSA
 * @classes: (nullable) (element-type LfCareer): class careers
 * @error: return location for a #GError
 *
 * What lf_enemy_catalog_new() does after looking the tables up; for
 * mods and tests that supply their own tables.  Every row is validated
 * (required keys "id", "behaviour", "affinity", "male-texture",
 * "corpse-texture", "attack-frames" and "team"; known nicks; frame
 * sequences of at most %LF_MOBILE_ENEMY_MAX_FRAMES entries; unique ids)
 * before the catalog exists.
 *
 * Returns: (transfer full) (nullable): the catalog, or %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
LfEnemyCatalog *
lf_enemy_catalog_new_from_data(
	GVariant       *enemies,
	GVariant       *encounters,
	LfMonsterFile  *monsters,
	GPtrArray      *classes,
	GError        **error
);

/**
 * lf_enemy_catalog_get_count:
 * @self: an #LfEnemyCatalog
 *
 * Returns: number of definitions
 */
guint
lf_enemy_catalog_get_count(LfEnemyCatalog *self);

/**
 * lf_enemy_catalog_get_ids:
 * @self: an #LfEnemyCatalog
 * @out_count: (out): number of ids
 *
 * Returns: (transfer none) (array length=out_count): the mobile ids,
 *   ascending
 */
const gint *
lf_enemy_catalog_get_ids(
	LfEnemyCatalog *self,
	guint          *out_count
);

/**
 * lf_enemy_catalog_lookup:
 * @self: an #LfEnemyCatalog
 * @mobile_id: a mobile id
 *
 * Returns: (transfer none) (nullable): the definition, or %NULL
 */
const LfMobileEnemy *
lf_enemy_catalog_lookup(
	LfEnemyCatalog *self,
	gint            mobile_id
);

/**
 * lf_enemy_catalog_adjust:
 * @self: an #LfEnemyCatalog
 * @mobile_id: an id already in the catalog
 * @min_health_delta: added to the minimum health, then clamped to 1..100000
 * @max_health_delta: added to the maximum health, then clamped the same way
 * @armor_delta: added to the armor, then clamped to 0..100000
 *
 * Mutates the owned definition. When the minimum ends above the
 * maximum, the maximum is raised to meet it.
 *
 * Returns: %FALSE when @mobile_id is not in the catalog
 */
gboolean
lf_enemy_catalog_adjust(
	LfEnemyCatalog *self,
	gint            mobile_id,
	gint            min_health_delta,
	gint            max_health_delta,
	gint            armor_delta
);

/**
 * lf_enemy_catalog_add_copy:
 * @self: an #LfEnemyCatalog
 * @new_id: an id the catalog does not have yet
 * @copy_of: an id to copy
 * @min_health_delta: added to the copy's minimum health
 * @max_health_delta: added to the copy's maximum health
 * @armor_delta: added to the copy's armor
 *
 * Inserts a deep copy under @new_id and applies the same clamps as
 * lf_enemy_catalog_adjust(). The copy keeps the original's textures.
 *
 * Returns: %FALSE when @new_id is already present or @copy_of is missing
 */
gboolean
lf_enemy_catalog_add_copy(
	LfEnemyCatalog *self,
	gint            new_id,
	gint            copy_of,
	gint            min_health_delta,
	gint            max_health_delta,
	gint            armor_delta
);

/**
 * lf_mobile_enemy_id_is_class:
 * @mobile_id: a mobile id
 *
 * Daggerfall Unity's DaggerfallEntity.IsClassEnemyId: bit 7 of the id
 * tells a class (humanoid, levelled to the player) from a monster, so
 * 0 .. 127 are monsters, 128 .. 255 classes, 256 .. 383 monsters
 * again, 384 .. 511 classes and so on.  Mods number new enemies by it.
 *
 * Returns: %TRUE for a class enemy id
 */
gboolean
lf_mobile_enemy_id_is_class(gint mobile_id);

/**
 * lf_enemy_catalog_insert:
 * @self: an #LfEnemyCatalog
 * @definition: the definition to add, or to replace the one of its id
 * @career: (nullable): the career to register for that id (Daggerfall
 *   Unity's RegisterCustomCareerTemplate), used in place of MONSTER.BSA
 *   or the class files; %NULL keeps what the id had
 *
 * How a mod extends the catalog (Daggerfall Unity mods append to
 * EnemyBasics.Enemies): the definition is copied, a new id joins the
 * id list.  The encounter lists are not changed
 * (lf_enemy_catalog_set_encounters()).
 */
void
lf_enemy_catalog_insert(
	LfEnemyCatalog      *self,
	const LfMobileEnemy *definition,
	LfCareer            *career
);

/**
 * lf_enemy_catalog_set_encounters:
 * @self: an #LfEnemyCatalog
 * @table: an existing random encounter list (0 .. 18 the dungeon
 *   types, 19 under water, 20 .. 37 the exterior tables, ...)
 * @ids: (array length=n_ids): mobile ids, weak to strong
 * @n_ids: their number, 1 .. 64
 *
 * Replaces one random encounter list (a mod's replacement of Daggerfall
 * Unity's RandomEncounters.EncounterTables entry).
 *
 * Returns: %FALSE (nothing changed) when @table does not exist, the
 *   list is empty or too long, or an id is not in the catalog
 */
gboolean
lf_enemy_catalog_set_encounters(
	LfEnemyCatalog *self,
	guint           table,
	const gint     *ids,
	guint           n_ids
);

/**
 * lf_enemy_catalog_get_encounters:
 * @self: an #LfEnemyCatalog
 * @table: a random encounter list index
 * @out_count: (out) (optional): its length
 *
 * Returns: (transfer none) (array length=out_count) (nullable): the
 *   list's mobile ids, or %NULL when @table does not exist
 */
const gint *
lf_enemy_catalog_get_encounters(
	LfEnemyCatalog *self,
	guint           table,
	guint          *out_count
);

/**
 * lf_enemy_catalog_get_encounter_table_count:
 * @self: an #LfEnemyCatalog
 *
 * Returns: the number of random encounter lists
 */
guint
lf_enemy_catalog_get_encounter_table_count(LfEnemyCatalog *self);

/**
 * lf_enemy_catalog_get_classic_encounters:
 * @self: an #LfEnemyCatalog
 * @table: a random encounter list index
 * @out_count: (out) (optional): its length
 *
 * The list of @table as the catalog was made (the encounters table),
 * whatever a pack selected since.
 *
 * Returns: (transfer none) (array length=out_count) (nullable): its
 *   mobile ids, or %NULL when @table does not exist or is empty
 */
const gint *
lf_enemy_catalog_get_classic_encounters(
	LfEnemyCatalog *self,
	guint           table,
	guint          *out_count
);

/**
 * lf_enemy_catalog_add_encounter_candidate:
 * @self: an #LfEnemyCatalog
 * @table: an existing random encounter list index
 * @ids: (array length=n_ids): mobile ids, weak to strong
 * @n_ids: their number, 1 .. 64
 *
 * Appends one of the lists @table may use (an enemy pack giving an
 * index several tables, Daggerfall Enemy Expansion's
 * DefaultTableReplacement rows).  Nothing is selected yet
 * (lf_enemy_catalog_select_encounters()).
 *
 * Returns: %FALSE (nothing added) when @table does not exist, the list
 *   is empty or too long, or an id is not in the catalog
 */
gboolean
lf_enemy_catalog_add_encounter_candidate(
	LfEnemyCatalog *self,
	guint           table,
	const gint     *ids,
	guint           n_ids
);

/**
 * lf_enemy_catalog_clear_encounter_candidates:
 * @self: an #LfEnemyCatalog
 * @table: a random encounter list index
 *
 * Forgets the candidate lists of @table; its current list stays.
 */
void
lf_enemy_catalog_clear_encounter_candidates(
	LfEnemyCatalog *self,
	guint           table
);

/**
 * lf_enemy_catalog_get_encounter_candidate_count:
 * @self: an #LfEnemyCatalog
 * @table: a random encounter list index
 *
 * Returns: the number of candidate lists of @table (0: the list is
 *   never re-picked)
 */
guint
lf_enemy_catalog_get_encounter_candidate_count(
	LfEnemyCatalog *self,
	guint           table
);

/**
 * lf_enemy_catalog_get_encounter_candidate:
 * @self: an #LfEnemyCatalog
 * @table: a random encounter list index
 * @candidate: which of its candidate lists
 * @out_count: (out) (optional): its length
 *
 * Returns: (transfer none) (array length=out_count) (nullable): the
 *   candidate's mobile ids, or %NULL when there is no such candidate
 */
const gint *
lf_enemy_catalog_get_encounter_candidate(
	LfEnemyCatalog *self,
	guint           table,
	guint           candidate,
	guint          *out_count
);

/**
 * lf_enemy_catalog_select_encounters:
 * @self: an #LfEnemyCatalog
 * @table: a random encounter list index
 * @candidate: which of its candidate lists
 *
 * Makes @candidate the list of @table (lf_enemy_catalog_set_encounters()).
 *
 * Returns: %FALSE when there is no such candidate
 */
gboolean
lf_enemy_catalog_select_encounters(
	LfEnemyCatalog *self,
	guint           table,
	guint           candidate
);

/**
 * lf_enemy_catalog_get_selected_encounters:
 * @self: an #LfEnemyCatalog
 * @table: a random encounter list index
 *
 * Returns: the candidate @table uses, or -1 when none was selected
 */
gint
lf_enemy_catalog_get_selected_encounters(
	LfEnemyCatalog *self,
	guint           table
);

/**
 * lf_enemy_catalog_select_dungeon_encounters:
 * @self: an #LfEnemyCatalog
 * @table: the dungeon's type, or the underwater list
 * @unknown2: the dungeon record header's Unknown2
 * @region: the dungeon's region index
 *
 * Daggerfall Enemy Expansion's pick for a dungeon (at its entry): the
 * classic DFRandom seeded with `(guint16) unknown2 ^ ((guint8) region
 * << 8)`, one `rand()` modulo the number of candidates; the same
 * dungeon always gets the same list.
 *
 * Returns: the candidate selected, or -1 when @table has none
 */
gint
lf_enemy_catalog_select_dungeon_encounters(
	LfEnemyCatalog *self,
	guint           table,
	guint32         unknown2,
	gint            region
);

/**
 * lf_enemy_catalog_select_random_encounters:
 * @self: an #LfEnemyCatalog
 * @table: a random encounter list index (the exterior tables 20 .. 37)
 * @random: the random source
 *
 * Re-picks @table among its candidates at random (the exterior tables,
 * on a climate change and on entering a location's area).
 *
 * Returns: the candidate selected, or -1 when @table has none
 */
gint
lf_enemy_catalog_select_random_encounters(
	LfEnemyCatalog *self,
	guint           table,
	LfRandom       *random
);

/**
 * lf_enemy_catalog_get_career:
 * @self: an #LfEnemyCatalog
 * @mobile_id: a mobile id
 *
 * Returns: (transfer none) (nullable): the career (MONSTER.BSA for
 *   monsters, the class for humanoids), or %NULL when the data lacks it
 */
LfCareer *
lf_enemy_catalog_get_career(
	LfEnemyCatalog *self,
	gint            mobile_id
);

/**
 * lf_enemy_catalog_get_name:
 * @self: an #LfEnemyCatalog
 * @mobile_id: a mobile id
 *
 * Returns: (transfer none) (nullable): the career's name from the
 *   user's data, or %NULL
 */
const gchar *
lf_enemy_catalog_get_name(
	LfEnemyCatalog *self,
	gint            mobile_id
);

/**
 * lf_enemy_catalog_pick_random_encounter:
 * @self: an #LfEnemyCatalog
 * @dungeon_type: the location's dungeon type (DFU `DungeonTypes`)
 * @player_level: the player's level
 * @in_water: the spawn point is under water
 * @random: the random source
 *
 * Daggerfall Unity's `RandomEncounters.ChooseRandomEnemy` for a random
 * RDB enemy marker.
 *
 * Returns: a mobile id, or -1 when the table has none
 */
gint
lf_enemy_catalog_pick_random_encounter(
	LfEnemyCatalog *self,
	gint            dungeon_type,
	gint            player_level,
	gboolean        in_water,
	LfRandom       *random
);

/**
 * LF_ENEMY_CATALOG_CLASSIC_SLOTS:
 *
 * Entries of classic's per-dungeon enemy tables (a random enemy
 * marker's flags index them).
 */
#define LF_ENEMY_CATALOG_CLASSIC_SLOTS (256)

/**
 * lf_enemy_catalog_classic_dungeon_slots:
 * @self: an #LfEnemyCatalog
 * @dungeon_type: the location's dungeon type
 * @player_level: the player's level
 * @seed: the dungeon record's location id
 * @out_dry: (out caller-allocates) (array fixed-size=256): mobile ids
 *   for markers above the water, -1 where the list is empty
 * @out_water: (out caller-allocates) (array fixed-size=256): mobile ids
 *   for markers under it
 *
 * Classic Daggerfall's random enemies (Daggerfall Unity RDBLayout
 * AddRandomEnemies without AlternateRandomEnemySelection): the classic
 * stream seeded with @seed fills 256 slots from the dungeon type's list,
 * then 256 from the underwater list, each with ChooseRandomEnemyType's
 * level window.  A random marker takes the slot its flags name, so all
 * markers of a slot in a dungeon spawn the same enemy.
 */
void
lf_enemy_catalog_classic_dungeon_slots(
	LfEnemyCatalog *self,
	gint            dungeon_type,
	gint            player_level,
	guint16         seed,
	gint           *out_dry,
	gint           *out_water
);

/**
 * lf_enemy_catalog_pick_alternate:
 * @self: an #LfEnemyCatalog
 * @dungeon_type: the location's dungeon type
 * @player_level: the player's level
 * @in_water: the marker is under water
 * @random: the random source
 *
 * Daggerfall Unity's AddRandomRDBEnemy (AlternateRandomEnemySelection):
 * the list's entry at the monster power (the player's level / 20,
 * clamped to 0 .. 1) times its length, 4 either way.
 *
 * Returns: a mobile id, or -1 when the list is empty
 */
gint
lf_enemy_catalog_pick_alternate(
	LfEnemyCatalog *self,
	gint            dungeon_type,
	gint            player_level,
	gboolean        in_water,
	LfRandom       *random
);

G_END_DECLS

#endif /* LF_ENEMY_CATALOG_H */
