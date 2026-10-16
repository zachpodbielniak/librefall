/*
 * lf-classic-save-tree.h - classic Daggerfall SAVETREE.DAT
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 U11.1.  The record tree of a classic save: header, building
 * records and a flat list of typed records linked by parent id.  Ported
 * from Daggerfall Unity's API/Save/SaveTree.cs, SaveTreeHeader.cs,
 * SaveTreeBuildingRecords.cs and SaveTreeBaseRecord.cs (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop); see docs/save/classic.org
 * and docs/licenses.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CLASSIC_SAVE_TREE_H
#define LF_CLASSIC_SAVE_TREE_H

#include <glib-object.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_CLASSIC_SAVE_TREE_VERSION:
 *
 * The only SAVETREE.DAT version classic writes (0x126).
 */
#define LF_CLASSIC_SAVE_TREE_VERSION (0x126)

/**
 * LF_CLASSIC_SAVE_TREE_HEADER_SIZE:
 *
 * Bytes of the SAVETREE.DAT header: version, position, map id, environment.
 */
#define LF_CLASSIC_SAVE_TREE_HEADER_SIZE (19)

/**
 * LF_CLASSIC_RECORD_ROOT_SIZE:
 *
 * Bytes of the common root every record starts with.
 */
#define LF_CLASSIC_RECORD_ROOT_SIZE (71)

/**
 * LF_CLASSIC_BUILDING_RECORD_SIZE:
 *
 * Bytes of one building record after the header.
 */
#define LF_CLASSIC_BUILDING_RECORD_SIZE (26)

/**
 * LF_CLASSIC_LIGHT_LENGTH_MULTIPLIER:
 *
 * Light records store their length divided by this (DFU
 * `SaveTreeBaseRecord.LightDataLengthMultiplier`).
 */
#define LF_CLASSIC_LIGHT_LENGTH_MULTIPLIER (39)

/**
 * LfClassicRecordType:
 * @LF_CLASSIC_RECORD_NULL: no type
 * @LF_CLASSIC_RECORD_WORLD: "World", parent of various objects
 * @LF_CLASSIC_RECORD_ITEM: "Flat", an item
 * @LF_CLASSIC_RECORD_CHARACTER: "User", the player character
 * @LF_CLASSIC_RECORD_CHARACTER_POSITION: "Move", where the player is when the game loads
 * @LF_CLASSIC_RECORD_CHARACTER_CAMERA: "Eye", the player's view
 * @LF_CLASSIC_RECORD_INTERACTABLE_3D_OBJECT: "3D", levers, switches, platforms
 * @LF_CLASSIC_RECORD_LIGHT: "Light" (length stored divided by 39)
 * @LF_CLASSIC_RECORD_NPC_FLAT: "Person"
 * @LF_CLASSIC_RECORD_SPELL: "Spell"
 * @LF_CLASSIC_RECORD_GUILD_MEMBERSHIP: "Guild"
 * @LF_CLASSIC_RECORD_DISEASE_OR_POISON: "Condition"
 * @LF_CLASSIC_RECORD_UNUSED_CLASS: "Class", unused
 * @LF_CLASSIC_RECORD_UNUSED_KEYWORD: "Keyword", unused
 * @LF_CLASSIC_RECORD_QBN_DATA: "Quest", compiled quest state
 * @LF_CLASSIC_RECORD_UNUSED_KEY_HOLDER: "Keyholder", unused
 * @LF_CLASSIC_RECORD_QUEST_HOLDER: "QuestHolder", the quest tree
 * @LF_CLASSIC_RECORD_UNUSED_NPC: "NPC", unused
 * @LF_CLASSIC_RECORD_ENEMY_MOBILE: "Monster"
 * @LF_CLASSIC_RECORD_TRAP: "Trap"
 * @LF_CLASSIC_RECORD_TRAPPED_SOUL: "Soul"
 * @LF_CLASSIC_RECORD_SPELLCASTING_CREATURE_LIST_HEAD: "Holder"
 * @LF_CLASSIC_RECORD_OPTIONS: "Options", user options
 * @LF_CLASSIC_RECORD_LOGBOOK: "Logbook"
 * @LF_CLASSIC_RECORD_BANK_ACCOUNT: "BankHolder"
 * @LF_CLASSIC_RECORD_UNUSED_BANK_INFO: "BankInfo", unused
 * @LF_CLASSIC_RECORD_UNUSED_SAFETY_BOX: "SafetyBox", unused
 * @LF_CLASSIC_RECORD_OLD_CLASS: "OldClass", the class before a transformation
 * @LF_CLASSIC_RECORD_OLD_GUILD: "OldGuild", guilds before a transformation
 * @LF_CLASSIC_RECORD_UNUSED_BLESS: "Bless", unused
 * @LF_CLASSIC_RECORD_POTION: "Potion"
 * @LF_CLASSIC_RECORD_DOOR: "Door"
 * @LF_CLASSIC_RECORD_TREASURE: "Scene"
 * @LF_CLASSIC_RECORD_MARKER: "Marker", spawn, quest and teleport markers
 * @LF_CLASSIC_RECORD_UNUSED_RUMOR: "Rumor", unused
 * @LF_CLASSIC_RECORD_GOODS: "Goods", items on shop shelves
 * @LF_CLASSIC_RECORD_UNUSED_DEED: "Deed", unused
 * @LF_CLASSIC_RECORD_HOUSE: "House"
 * @LF_CLASSIC_RECORD_NON_WORLD: "NonWorld", parent of various objects
 * @LF_CLASSIC_RECORD_REGION_MARK: "RegionMark"
 * @LF_CLASSIC_RECORD_NPC_MARK: "NPCmark"
 * @LF_CLASSIC_RECORD_ONE_SHOT: "OneShot", a hit effect
 * @LF_CLASSIC_RECORD_MYSTERY_RECORD_2: referenced but never present
 * @LF_CLASSIC_RECORD_CORPSE: a dead mobile
 * @LF_CLASSIC_RECORD_NPC: an NPC
 * @LF_CLASSIC_RECORD_GENERIC_NPC: a generic NPC
 * @LF_CLASSIC_RECORD_DUNGEON_AUTOMAP_DATA: dungeon automap (large, mostly zero)
 * @LF_CLASSIC_RECORD_CONTAINER: "item holder" (sprite index 4: the wagon)
 * @LF_CLASSIC_RECORD_NPC_MOBILE: mobile NPCs outside
 * @LF_CLASSIC_RECORD_ITEM_LEFT_FOR_REPAIR: an item at a repairer
 * @LF_CLASSIC_RECORD_TAVERN_ROOM: items left in a tavern room
 * @LF_CLASSIC_RECORD_QUEST_NPC: a quest NPC ("Qbn questor")
 *
 * SAVETREE.DAT record types (DFU `RecordTypes`).  Types outside this
 * list are kept as raw values (lf_classic_record_get_type_id()).
 */
typedef enum {
	LF_CLASSIC_RECORD_NULL = 0x00,
	LF_CLASSIC_RECORD_WORLD = 0x01,
	LF_CLASSIC_RECORD_ITEM = 0x02,
	LF_CLASSIC_RECORD_CHARACTER = 0x03,
	LF_CLASSIC_RECORD_CHARACTER_POSITION = 0x04,
	LF_CLASSIC_RECORD_CHARACTER_CAMERA = 0x05,
	LF_CLASSIC_RECORD_INTERACTABLE_3D_OBJECT = 0x06,
	LF_CLASSIC_RECORD_LIGHT = 0x07,
	LF_CLASSIC_RECORD_NPC_FLAT = 0x08,
	LF_CLASSIC_RECORD_SPELL = 0x09,
	LF_CLASSIC_RECORD_GUILD_MEMBERSHIP = 0x0a,
	LF_CLASSIC_RECORD_DISEASE_OR_POISON = 0x0b,
	LF_CLASSIC_RECORD_UNUSED_CLASS = 0x0c,
	LF_CLASSIC_RECORD_UNUSED_KEYWORD = 0x0d,
	LF_CLASSIC_RECORD_QBN_DATA = 0x0e,
	LF_CLASSIC_RECORD_UNUSED_KEY_HOLDER = 0x0f,
	LF_CLASSIC_RECORD_QUEST_HOLDER = 0x10,
	LF_CLASSIC_RECORD_UNUSED_NPC = 0x11,
	LF_CLASSIC_RECORD_ENEMY_MOBILE = 0x12,
	LF_CLASSIC_RECORD_TRAP = 0x13,
	LF_CLASSIC_RECORD_TRAPPED_SOUL = 0x14,
	LF_CLASSIC_RECORD_SPELLCASTING_CREATURE_LIST_HEAD = 0x16,
	LF_CLASSIC_RECORD_OPTIONS = 0x17,
	LF_CLASSIC_RECORD_LOGBOOK = 0x18,
	LF_CLASSIC_RECORD_BANK_ACCOUNT = 0x19,
	LF_CLASSIC_RECORD_UNUSED_BANK_INFO = 0x1a,
	LF_CLASSIC_RECORD_UNUSED_SAFETY_BOX = 0x1b,
	LF_CLASSIC_RECORD_OLD_CLASS = 0x1c,
	LF_CLASSIC_RECORD_OLD_GUILD = 0x1d,
	LF_CLASSIC_RECORD_UNUSED_BLESS = 0x1e,
	LF_CLASSIC_RECORD_POTION = 0x1f,
	LF_CLASSIC_RECORD_DOOR = 0x20,
	LF_CLASSIC_RECORD_TREASURE = 0x21,
	LF_CLASSIC_RECORD_MARKER = 0x22,
	LF_CLASSIC_RECORD_UNUSED_RUMOR = 0x23,
	LF_CLASSIC_RECORD_GOODS = 0x24,
	LF_CLASSIC_RECORD_UNUSED_DEED = 0x25,
	LF_CLASSIC_RECORD_HOUSE = 0x26,
	LF_CLASSIC_RECORD_NON_WORLD = 0x27,
	LF_CLASSIC_RECORD_REGION_MARK = 0x28,
	LF_CLASSIC_RECORD_NPC_MARK = 0x29,
	LF_CLASSIC_RECORD_ONE_SHOT = 0x2a,
	LF_CLASSIC_RECORD_MYSTERY_RECORD_2 = 0x2b,
	LF_CLASSIC_RECORD_CORPSE = 0x2c,
	LF_CLASSIC_RECORD_NPC = 0x2d,
	LF_CLASSIC_RECORD_GENERIC_NPC = 0x2e,
	LF_CLASSIC_RECORD_DUNGEON_AUTOMAP_DATA = 0x33,
	LF_CLASSIC_RECORD_CONTAINER = 0x34,
	LF_CLASSIC_RECORD_NPC_MOBILE = 0x35,
	LF_CLASSIC_RECORD_ITEM_LEFT_FOR_REPAIR = 0x36,
	LF_CLASSIC_RECORD_TAVERN_ROOM = 0x40,
	LF_CLASSIC_RECORD_QUEST_NPC = 0x41
} LfClassicRecordType;

GType lf_classic_record_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CLASSIC_RECORD_TYPE (lf_classic_record_type_get_type())

/**
 * LfClassicEnvironment:
 * @LF_CLASSIC_ENVIRONMENT_UNKNOWN: a value classic does not write
 * @LF_CLASSIC_ENVIRONMENT_OUTSIDE: outside
 * @LF_CLASSIC_ENVIRONMENT_BUILDING: in a building
 * @LF_CLASSIC_ENVIRONMENT_DUNGEON: in a dungeon
 *
 * Where the player was when the game was saved (SAVETREE.DAT header).
 */
typedef enum {
	LF_CLASSIC_ENVIRONMENT_UNKNOWN = 0,
	LF_CLASSIC_ENVIRONMENT_OUTSIDE = 1,
	LF_CLASSIC_ENVIRONMENT_BUILDING = 2,
	LF_CLASSIC_ENVIRONMENT_DUNGEON = 3
} LfClassicEnvironment;

GType lf_classic_environment_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CLASSIC_ENVIRONMENT (lf_classic_environment_get_type())

/* --- one record --- */

/**
 * LfClassicRecord:
 *
 * One SAVETREE.DAT record: its 71-byte root (type, orientation, world
 * position, pictures, ids, time, links) and the bytes after it.  The
 * tree owns its records; children are referenced by their parent and
 * a record's parent pointer is cleared when the parent goes away.
 */
typedef struct _LfClassicRecord LfClassicRecord;

GType lf_classic_record_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CLASSIC_RECORD (lf_classic_record_get_type())

/**
 * lf_classic_record_ref:
 * @self: an #LfClassicRecord
 *
 * Returns: (transfer full): @self
 */
LfClassicRecord *
lf_classic_record_ref(LfClassicRecord *self);

/**
 * lf_classic_record_unref:
 * @self: (nullable): an #LfClassicRecord
 */
void
lf_classic_record_unref(LfClassicRecord *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfClassicRecord, lf_classic_record_unref)

/**
 * lf_classic_record_get_type_id:
 * @self: an #LfClassicRecord
 *
 * Returns: the raw record type byte (an #LfClassicRecordType value for
 *   known types)
 */
guint
lf_classic_record_get_type_id(const LfClassicRecord *self);

/**
 * lf_classic_record_get_record_type:
 * @self: an #LfClassicRecord
 *
 * Returns: the record type
 */
LfClassicRecordType
lf_classic_record_get_record_type(const LfClassicRecord *self);

/**
 * lf_classic_record_get_id:
 * @self: an #LfClassicRecord
 *
 * Returns: the record id ("map id"), unique within a save
 */
guint32
lf_classic_record_get_id(const LfClassicRecord *self);

/**
 * lf_classic_record_get_parent_id:
 * @self: an #LfClassicRecord
 *
 * Returns: the parent's record id (no parent record: a top-level record)
 */
guint32
lf_classic_record_get_parent_id(const LfClassicRecord *self);

/**
 * lf_classic_record_get_parent_type_id:
 * @self: an #LfClassicRecord
 *
 * Returns: the parent's record type as the root stores it
 */
guint32
lf_classic_record_get_parent_type_id(const LfClassicRecord *self);

/**
 * lf_classic_record_get_position:
 * @self: an #LfClassicRecord
 * @world_x: (out) (optional): world X
 * @world_y: (out) (optional): world Y (height)
 * @world_z: (out) (optional): world Z
 *
 * The record's position in Daggerfall world units.
 */
void
lf_classic_record_get_position(
	const LfClassicRecord *self,
	gint32                *world_x,
	gint32                *world_y,
	gint32                *world_z
);

/**
 * lf_classic_record_get_orientation:
 * @self: an #LfClassicRecord
 * @pitch: (out) (optional): pitch (-256 looks up .. 256 looks down)
 * @yaw: (out) (optional): yaw (2048 units are a full turn)
 * @roll: (out) (optional): roll
 */
void
lf_classic_record_get_orientation(
	const LfClassicRecord *self,
	gint16                *pitch,
	gint16                *yaw,
	gint16                *roll
);

/**
 * lf_classic_record_get_sprite_index:
 * @self: an #LfClassicRecord
 *
 * Returns: the "3d view picture" (a container's 4 marks the wagon)
 */
guint16
lf_classic_record_get_sprite_index(const LfClassicRecord *self);

/**
 * lf_classic_record_get_quest_id:
 * @self: an #LfClassicRecord
 *
 * Returns: the quest the record belongs to, 0 for none
 */
guint8
lf_classic_record_get_quest_id(const LfClassicRecord *self);

/**
 * lf_classic_record_get_time:
 * @self: an #LfClassicRecord
 *
 * Returns: the root's time field, in game minutes
 */
guint32
lf_classic_record_get_time(const LfClassicRecord *self);

/**
 * lf_classic_record_is_failed:
 * @self: an #LfClassicRecord
 *
 * Returns: %TRUE when the record was too short for its root (its root
 *   fields are zero)
 */
gboolean
lf_classic_record_is_failed(const LfClassicRecord *self);

/**
 * lf_classic_record_get_data:
 * @self: an #LfClassicRecord
 *
 * Returns: (transfer full): the bytes after the root (empty for failed
 *   records)
 */
GBytes *
lf_classic_record_get_data(const LfClassicRecord *self);

/**
 * lf_classic_record_get_stream:
 * @self: an #LfClassicRecord
 *
 * Returns: (transfer full): every byte of the record, root included
 */
GBytes *
lf_classic_record_get_stream(const LfClassicRecord *self);

/**
 * lf_classic_record_get_parent:
 * @self: an #LfClassicRecord
 *
 * Returns: (transfer none) (nullable): the parent record, %NULL for
 *   top-level records (whose parent is the tree's root)
 */
LfClassicRecord *
lf_classic_record_get_parent(const LfClassicRecord *self);

/**
 * lf_classic_record_get_child_count:
 * @self: an #LfClassicRecord
 *
 * Returns: the number of children
 */
guint
lf_classic_record_get_child_count(const LfClassicRecord *self);

/**
 * lf_classic_record_get_child:
 * @self: an #LfClassicRecord
 * @index: a child index
 *
 * Returns: (transfer none) (nullable): the child
 */
LfClassicRecord *
lf_classic_record_get_child(
	const LfClassicRecord *self,
	guint                  index
);

/* --- the tree --- */

#define LF_TYPE_CLASSIC_SAVE_TREE (lf_classic_save_tree_get_type())

G_DECLARE_FINAL_TYPE(LfClassicSaveTree, lf_classic_save_tree, LF, CLASSIC_SAVE_TREE, GObject)

/**
 * LfClassicSaveTree:
 *
 * A parsed SAVETREE.DAT.  Records are read in file order: each one is a
 * 32-bit length then the record (light records store their length
 * divided by 39).  Zero-length records are skipped, a record that would
 * run past the end stops reading (DFU behaviour for damaged saves), a
 * duplicate id is counted and dropped, and records whose parent id is
 * not in the file become children of the root.
 */

/**
 * lf_classic_save_tree_new_from_bytes:
 * @bytes: SAVETREE.DAT contents
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the tree, or %NULL with
 *   %LF_ERROR_INVALID_DATA (short header, wrong version, short
 *   building records)
 */
LfClassicSaveTree *
lf_classic_save_tree_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_classic_save_tree_new_from_file:
 * @path: a SAVETREE.DAT
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the tree, or %NULL with
 *   %LF_ERROR_IO or %LF_ERROR_INVALID_DATA
 */
LfClassicSaveTree *
lf_classic_save_tree_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_classic_save_tree_get_header_position:
 * @self: an #LfClassicSaveTree
 * @world_x: (out) (optional): world X
 * @world_y: (out) (optional): world Y
 * @world_z: (out) (optional): world Z
 *
 * The header's character position (classic places the player by the
 * %LF_CLASSIC_RECORD_CHARACTER_POSITION record, not this).
 */
void
lf_classic_save_tree_get_header_position(
	LfClassicSaveTree *self,
	gint32            *world_x,
	gint32            *world_y,
	gint32            *world_z
);

/**
 * lf_classic_save_tree_get_map_id:
 * @self: an #LfClassicSaveTree
 *
 * Returns: the current location's map id, 0xffff outside locations
 */
guint16
lf_classic_save_tree_get_map_id(LfClassicSaveTree *self);

/**
 * lf_classic_save_tree_get_environment:
 * @self: an #LfClassicSaveTree
 *
 * Returns: where the player was
 */
LfClassicEnvironment
lf_classic_save_tree_get_environment(LfClassicSaveTree *self);

/**
 * lf_classic_save_tree_get_building_count:
 * @self: an #LfClassicSaveTree
 *
 * Returns: building records of the current location
 */
guint
lf_classic_save_tree_get_building_count(LfClassicSaveTree *self);

/**
 * lf_classic_save_tree_get_building:
 * @self: an #LfClassicSaveTree
 * @index: a building index
 * @out_name_seed: (out) (optional): the name seed
 * @out_faction_id: (out) (optional): the owning faction
 * @out_sector: (out) (optional): the sector
 * @out_location_id: (out) (optional): the location id
 * @out_building_type: (out) (optional): the RMB building type
 * @out_quality: (out) (optional): the quality
 *
 * Returns: %TRUE when @index is in range
 */
gboolean
lf_classic_save_tree_get_building(
	LfClassicSaveTree *self,
	guint              index,
	guint16           *out_name_seed,
	guint16           *out_faction_id,
	gint16            *out_sector,
	guint16           *out_location_id,
	guint8            *out_building_type,
	guint8            *out_quality
);

/**
 * lf_classic_save_tree_get_record_count:
 * @self: an #LfClassicSaveTree
 *
 * Returns: the records kept (duplicates dropped)
 */
guint
lf_classic_save_tree_get_record_count(LfClassicSaveTree *self);

/**
 * lf_classic_save_tree_get_duplicate_count:
 * @self: an #LfClassicSaveTree
 *
 * Returns: records dropped because their id was already used
 */
guint
lf_classic_save_tree_get_duplicate_count(LfClassicSaveTree *self);

/**
 * lf_classic_save_tree_get_record:
 * @self: an #LfClassicSaveTree
 * @index: a record index, file order
 *
 * Returns: (transfer none) (nullable): the record
 */
LfClassicRecord *
lf_classic_save_tree_get_record(
	LfClassicSaveTree *self,
	guint              index
);

/**
 * lf_classic_save_tree_lookup:
 * @self: an #LfClassicSaveTree
 * @record_id: a record id
 *
 * Returns: (transfer none) (nullable): the record with that id
 */
LfClassicRecord *
lf_classic_save_tree_lookup(
	LfClassicSaveTree *self,
	guint32            record_id
);

/**
 * lf_classic_save_tree_get_root_count:
 * @self: an #LfClassicSaveTree
 *
 * Returns: top-level records (children of the root)
 */
guint
lf_classic_save_tree_get_root_count(LfClassicSaveTree *self);

/**
 * lf_classic_save_tree_get_root_record:
 * @self: an #LfClassicSaveTree
 * @index: a top-level index
 *
 * Returns: (transfer none) (nullable): the top-level record
 */
LfClassicRecord *
lf_classic_save_tree_get_root_record(
	LfClassicSaveTree *self,
	guint              index
);

/**
 * lf_classic_save_tree_find_records:
 * @self: an #LfClassicSaveTree
 * @type: the record type wanted
 * @root: (nullable): search below this record (itself included); %NULL
 *   searches the whole tree
 *
 * DFU `SaveTree.FindRecords`: depth first, parents before children.
 *
 * Returns: (transfer container) (element-type LfClassicRecord): the
 *   matching records
 */
GPtrArray *
lf_classic_save_tree_find_records(
	LfClassicSaveTree   *self,
	LfClassicRecordType  type,
	LfClassicRecord     *root
);

/**
 * lf_classic_save_tree_find_record:
 * @self: an #LfClassicSaveTree
 * @type: the record type wanted
 * @root: (nullable): search below this record, %NULL for the whole tree
 *
 * Returns: (transfer none) (nullable): the first match
 */
LfClassicRecord *
lf_classic_save_tree_find_record(
	LfClassicSaveTree   *self,
	LfClassicRecordType  type,
	LfClassicRecord     *root
);

G_END_DECLS

#endif /* LF_CLASSIC_SAVE_TREE_H */
