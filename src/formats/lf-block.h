/*
 * lf-block.h - decoded BLOCKS.BSA records (RMB city blocks, RDB dungeon blocks)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Record shapes follow Daggerfall Unity's DFBlock (MIT); field names are
 * DFU's in snake_case so layout code (RMBLayout, RDBLayout) ports 1:1.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BLOCK_H
#define LF_BLOCK_H

#include <glib-object.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_RMB_TILES_PER_BLOCK:
 *
 * Ground tiles along one side of an RMB block (16 x 16 tiles).
 */
#define LF_RMB_TILES_PER_BLOCK (16)

/**
 * LF_RMB_AUTOMAP_SIZE:
 *
 * Width and height of an RMB block's automap image (64 x 64 bytes).
 */
#define LF_RMB_AUTOMAP_SIZE (64)

/**
 * LF_RMB_MAX_SUBRECORDS:
 *
 * Fixed number of slots in the RMB header tables (block positions,
 * building data, block data sizes, other names); at most this many
 * building subrecords can be present.
 */
#define LF_RMB_MAX_SUBRECORDS (32)

/**
 * LF_RMB_MAX_RECORDS:
 *
 * The most records one list of a block may hold (a building's models,
 * flats, section 3, people or doors, the block's misc models or misc
 * flats).  The classic RMB record stores these counts in a byte (255);
 * Daggerfall Unity's world data keeps them in plain arrays, so a JSON
 * or YAML block may carry more, up to this bound of the 16-bit
 * in-memory counts.
 */
#define LF_RMB_MAX_RECORDS (65535)

/**
 * LF_RMB_MAX_TEXTURE_ARCHIVE:
 *
 * The highest flat texture archive world data may name.  Classic
 * records hold 9 bits (511); Daggerfall Unity reads `TextureArchive` as
 * an int but keys its billboard materials by a 16-bit archive
 * (MaterialReader.MakeTextureKey), so archives that differ by 65536
 * collide there; librefall accepts the distinct range.
 */
#define LF_RMB_MAX_TEXTURE_ARCHIVE (65535)

/**
 * LF_RMB_MAX_TEXTURE_RECORD:
 *
 * The highest flat texture record world data may name: Daggerfall
 * Unity keys billboard materials by a byte record (classic records hold
 * 7 bits, 127).
 */
#define LF_RMB_MAX_TEXTURE_RECORD (255)

/**
 * LF_RMB_GROUND_HEADER_SIZE:
 *
 * Size of the unknown header in front of the RMB ground data.
 */
#define LF_RMB_GROUND_HEADER_SIZE (8)

/**
 * LF_RDB_MODEL_REFERENCE_COUNT:
 *
 * Fixed number of entries in an RDB model reference list (unused
 * entries have a model id number of 0).
 */
#define LF_RDB_MODEL_REFERENCE_COUNT (750)

/**
 * LfRmbBlockPart:
 * @LF_RMB_BLOCK_PART_EXTERIOR: the outside of a building (DFU `Exterior`)
 * @LF_RMB_BLOCK_PART_INTERIOR: the inside of a building (DFU `Interior`)
 *
 * Selects one of the two record sets of an RMB building subrecord.
 */
typedef enum {
	LF_RMB_BLOCK_PART_EXTERIOR,
	LF_RMB_BLOCK_PART_INTERIOR
} LfRmbBlockPart;

GType lf_rmb_block_part_get_type(void) G_GNUC_CONST;
#define LF_TYPE_RMB_BLOCK_PART (lf_rmb_block_part_get_type())

/**
 * LfRdbResourceType:
 * @LF_RDB_RESOURCE_TYPE_MODEL: a 3D model (`Model`, 0x01)
 * @LF_RDB_RESOURCE_TYPE_LIGHT: a light source (`Light`, 0x02)
 * @LF_RDB_RESOURCE_TYPE_FLAT: a billboard, marker or NPC (`Flat`, 0x03)
 *
 * The kind of an RDB object (DFU `RdbResourceTypes`).  The values are
 * the on-disk type bytes; any other byte makes the block invalid.
 */
typedef enum {
	LF_RDB_RESOURCE_TYPE_MODEL = 0x01,
	LF_RDB_RESOURCE_TYPE_LIGHT = 0x02,
	LF_RDB_RESOURCE_TYPE_FLAT = 0x03
} LfRdbResourceType;

GType lf_rdb_resource_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_RDB_RESOURCE_TYPE (lf_rdb_resource_type_get_type())

/**
 * LfRdbType:
 * @LF_RDB_TYPE_UNKNOWN: name prefix not recognised
 * @LF_RDB_TYPE_BORDER: "B" blocks, dungeon border pieces
 * @LF_RDB_TYPE_NORMAL: "N" blocks, ordinary dungeon pieces
 * @LF_RDB_TYPE_WET: "W" blocks, flooded dungeon pieces
 * @LF_RDB_TYPE_QUEST: "S" blocks, quest (special) pieces
 * @LF_RDB_TYPE_MAUSOLEUM: "M" blocks, mausoleums
 * @LF_RDB_TYPE_START: a dungeon start block (never derived from a name;
 *   kept for parity with DFU `RdbTypes.Start`)
 *
 * The dungeon block family encoded in the first letter of an RDB name
 * (DFU `RdbTypes`).
 */
typedef enum {
	LF_RDB_TYPE_UNKNOWN,
	LF_RDB_TYPE_BORDER,
	LF_RDB_TYPE_NORMAL,
	LF_RDB_TYPE_WET,
	LF_RDB_TYPE_QUEST,
	LF_RDB_TYPE_MAUSOLEUM,
	LF_RDB_TYPE_START
} LfRdbType;

GType lf_rdb_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_RDB_TYPE (lf_rdb_type_get_type())

/**
 * lf_rdb_type_from_name:
 * @block_name: an RDB block name such as "N0000071.RDB"
 *
 * Classifies a dungeon block by the first letter of its name (DFU
 * `BlocksFile.GetRdbType`).  The comparison is case-sensitive, as in
 * DFU; BLOCKS.BSA names are upper case.
 *
 * Returns: the block family, or %LF_RDB_TYPE_UNKNOWN
 */
LfRdbType
lf_rdb_type_from_name(const gchar *block_name);

/* ------------------------------------------------------------------ */
/* RMB records                                                         */
/* ------------------------------------------------------------------ */

/**
 * LfRmbBlockPosition:
 * @unknown1: unknown
 * @unknown2: unknown
 * @x_pos: building origin X inside the block, Daggerfall units
 * @z_pos: building origin Z inside the block
 * @y_rotation: building rotation about Y (divide by
 *   %LF_BLOCKS_ROTATION_DIVISOR for degrees)
 *
 * One entry of the RMB header's 32-entry block position table (DFU
 * `RmbFldBlockPositions`), 20 bytes on disk.
 */
typedef struct {
	guint32 unknown1;
	guint32 unknown2;
	gint32  x_pos;
	gint32  z_pos;
	gint32  y_rotation;
} LfRmbBlockPosition;

/**
 * LfRmbBuildingData:
 * @name_seed: seed used to generate the building's name
 * @service_time_limit: service time limit (DFU internal)
 * @unknown: unknown
 * @unknown2: unknown
 * @unknown3: unknown
 * @unknown4: unknown
 * @faction_id: faction owning the building
 * @sector: sector (signed)
 * @location_id: location id
 * @building_type: DFU `DFLocation.BuildingTypes` value as stored (one byte)
 * @quality: building quality
 *
 * One entry of the RMB header's 32-entry building data list (DFU
 * `DFLocation.BuildingData`), 26 bytes on disk.  Entry i describes
 * building subrecord i.
 */
typedef struct {
	guint16 name_seed;
	guint32 service_time_limit;
	guint16 unknown;
	guint16 unknown2;
	guint32 unknown3;
	guint32 unknown4;
	guint16 faction_id;
	gint16  sector;
	guint16 location_id;
	guint8  building_type;
	guint8  quality;
} LfRmbBuildingData;

/**
 * LfRmbGroundTile:
 * @tile_bitfield: the raw byte
 * @texture_record: `tile_bitfield & 0x3f`, a record in the climate's
 *   ground texture archive
 * @is_rotated: bit 0x40
 * @is_flipped: bit 0x80
 *
 * One of the 16 x 16 ground tiles of an RMB block (DFU `RmbGroundTiles`).
 */
typedef struct {
	guint8   tile_bitfield;
	gint32   texture_record;
	gboolean is_rotated;
	gboolean is_flipped;
} LfRmbGroundTile;

/**
 * LfRmbGroundScenery:
 * @tile_bitfield: the raw byte
 * @unknown1: `tile_bitfield & 0x03` (0 when the byte is 0xff)
 * @texture_record: `tile_bitfield / 4 - 1`, a record in the climate's
 *   scenery archive; -1 for no scenery (also when the byte is 0xff)
 *
 * One of the 16 x 16 scenery cells of an RMB block (DFU
 * `RmbGroundScenery`).
 */
typedef struct {
	guint8 tile_bitfield;
	gint32 unknown1;
	gint32 texture_record;
} LfRmbGroundScenery;

/**
 * LfRmbBlockHeader:
 * @position: offset of the header inside the block record
 * @num_3d_object_records: number of model records
 * @num_flat_object_records: number of flat records
 * @num_section3_records: number of section 3 records
 * @num_people_records: number of people records
 * @num_door_records: number of door records
 * @unknown1: unknown
 * @unknown2: unknown
 * @unknown3: unknown
 * @unknown4: unknown
 * @unknown5: unknown
 * @unknown6: unknown
 *
 * Header of one exterior or interior record set (DFU `RmbBlockHeader`),
 * 17 bytes on disk.  The classic record stores each count in a byte;
 * world data (Daggerfall Unity JSON or YAML) carries any number of
 * records up to %LF_RMB_MAX_RECORDS, so the counts are 16-bit here.
 */
typedef struct {
	gint64  position;
	guint16 num_3d_object_records;
	guint16 num_flat_object_records;
	guint16 num_section3_records;
	guint16 num_people_records;
	guint16 num_door_records;
	gint16  unknown1;
	gint16  unknown2;
	gint16  unknown3;
	gint16  unknown4;
	gint16  unknown5;
	gint16  unknown6;
} LfRmbBlockHeader;

/**
 * LfRmbModelRecord:
 * @model_id_num: ARCH3D model id, `object_id1 * 100 + object_id2`
 *   (DFU keeps the decimal string in `ModelId` too)
 * @object_id1: high part of the model id
 * @object_id2: low part of the model id
 * @object_type: object type
 * @unknown1: unknown
 * @unknown2: unknown
 * @unknown3: unknown
 * @null_value1: always zero in shipped data
 * @x_pos1: first position copy, X
 * @y_pos1: first position copy, Y
 * @z_pos1: first position copy, Z
 * @x_pos: position X, Daggerfall units
 * @y_pos: position Y (Daggerfall Y points down)
 * @z_pos: position Z
 * @x_scale: never stored on disk; always 0 (DFU world data replacement)
 * @y_scale: never stored on disk; always 0
 * @z_scale: never stored on disk; always 0
 * @null_value2: always zero in shipped data
 * @x_rotation: not stored on disk; always 0
 * @y_rotation: rotation about Y (divide by %LF_BLOCKS_ROTATION_DIVISOR
 *   for degrees)
 * @z_rotation: not stored on disk; always 0
 * @unknown4: unknown
 * @null_value3: always zero in shipped data
 * @unknown5: unknown
 * @null_value4: always zero in shipped data
 *
 * A 3D object placed in an RMB block, either inside a building record
 * set or as a block-level "misc" model (DFU `RmbBlock3dObjectRecord`),
 * 66 bytes on disk.
 */
typedef struct {
	guint32 model_id_num;
	gint16  object_id1;
	guint8  object_id2;
	guint8  object_type;
	guint32 unknown1;
	guint32 unknown2;
	guint32 unknown3;
	guint64 null_value1;
	gint32  x_pos1;
	gint32  y_pos1;
	gint32  z_pos1;
	gint32  x_pos;
	gint32  y_pos;
	gint32  z_pos;
	gfloat  x_scale;
	gfloat  y_scale;
	gfloat  z_scale;
	guint32 null_value2;
	gint16  x_rotation;
	gint16  y_rotation;
	gint16  z_rotation;
	guint16 unknown4;
	guint32 null_value3;
	guint32 unknown5;
	guint16 null_value4;
} LfRmbModelRecord;

/**
 * LfRmbFlatRecord:
 * @position: offset of the record inside the block record
 * @x_pos: position X, Daggerfall units
 * @y_pos: position Y
 * @z_pos: position Z
 * @texture_bitfield: raw texture word, `archive << 7 | record`
 * @texture_archive: TEXTURE.nnn archive (`texture_bitfield >> 7`)
 * @texture_record: record in the archive (`texture_bitfield & 0x7f`)
 * @faction_id: faction id (signed, as DFU reads it)
 * @flags: flags
 *
 * A billboard ("flat") placed in an RMB block (DFU
 * `RmbBlockFlatObjectRecord`), 17 bytes on disk.
 *
 * World data may name a custom archive past 511 (up to
 * %LF_RMB_MAX_TEXTURE_ARCHIVE, record up to %LF_RMB_MAX_TEXTURE_RECORD)
 * whose images only a mod's `Textures/<archive>_<record>-<frame>.png`
 * provides; @texture_bitfield is then 0, since the classic word holds
 * 9 bits of archive and 7 of record.
 */
typedef struct {
	gint64  position;
	gint32  x_pos;
	gint32  y_pos;
	gint32  z_pos;
	guint16 texture_bitfield;
	gint    texture_archive;
	gint    texture_record;
	gint16  faction_id;
	guint8  flags;
} LfRmbFlatRecord;

/**
 * LfRmbPeopleRecord:
 * @position: offset of the record inside the block record
 * @x_pos: position X, Daggerfall units
 * @y_pos: position Y
 * @z_pos: position Z
 * @texture_bitfield: raw texture word, `archive << 7 | record`
 * @texture_archive: TEXTURE.nnn archive (`texture_bitfield >> 7`)
 * @texture_record: record in the archive (`texture_bitfield & 0x7f`)
 * @faction_id: faction id (signed, as DFU reads it)
 * @flags: flags
 *
 * An NPC placed in an RMB building record set (DFU
 * `RmbBlockPeopleRecord`); same 17-byte layout as #LfRmbFlatRecord.
 *
 * World data may name a custom archive past 511 (up to
 * %LF_RMB_MAX_TEXTURE_ARCHIVE, record up to %LF_RMB_MAX_TEXTURE_RECORD)
 * whose images only a mod's `Textures/<archive>_<record>-<frame>.png`
 * provides; @texture_bitfield is then 0, since the classic word holds
 * 9 bits of archive and 7 of record.
 */
typedef struct {
	gint64  position;
	gint32  x_pos;
	gint32  y_pos;
	gint32  z_pos;
	guint16 texture_bitfield;
	gint    texture_archive;
	gint    texture_record;
	gint16  faction_id;
	guint8  flags;
} LfRmbPeopleRecord;

/**
 * LfRmbSection3Record:
 * @x_pos: position X
 * @y_pos: position Y
 * @z_pos: position Z
 * @unknown1: unknown
 * @unknown2: unknown
 * @unknown3: unknown
 *
 * An RMB "section 3" record of unknown purpose (DFU
 * `RmbBlockSection3Record`), 16 bytes on disk.
 */
typedef struct {
	gint32 x_pos;
	gint32 y_pos;
	gint32 z_pos;
	guint8 unknown1;
	guint8 unknown2;
	gint16 unknown3;
} LfRmbSection3Record;

/**
 * LfRmbDoorRecord:
 * @position: offset of the record inside the block record (DFU stores
 *   it as a 32-bit value and uses it to identify doors)
 * @x_pos: position X
 * @y_pos: position Y
 * @z_pos: position Z
 * @y_rotation: closed rotation about Y
 * @open_rotation: open rotation
 * @door_model_index: index of the door model
 * @unknown: unknown
 * @null_value1: always zero in shipped data
 *
 * A door of an RMB building interior (DFU `RmbBlockDoorRecord`),
 * 19 bytes on disk.
 */
typedef struct {
	gint32 position;
	gint32 x_pos;
	gint32 y_pos;
	gint32 z_pos;
	gint16 y_rotation;
	gint16 open_rotation;
	guint8 door_model_index;
	guint8 unknown;
	guint8 null_value1;
} LfRmbDoorRecord;

/**
 * LfRmbSubRecord:
 * @x_pos: building origin X, copied from the block position table
 * @z_pos: building origin Z, copied from the block position table
 * @y_rotation: building rotation, copied from the block position table
 * @exterior_header: header of the exterior record set
 * @interior_header: header of the interior record set
 *
 * One building of an RMB block (DFU `RmbSubRecord`).  The record arrays
 * of each part are returned by lf_rmb_block_get_models() and friends.
 */
typedef struct {
	gint32           x_pos;
	gint32           z_pos;
	gint32           y_rotation;
	LfRmbBlockHeader exterior_header;
	LfRmbBlockHeader interior_header;
} LfRmbSubRecord;

#define LF_TYPE_RMB_BLOCK (lf_rmb_block_get_type())

/**
 * LfRmbBlock:
 *
 * A decoded RMB (city block) record: the fixed FLD header (record
 * counts, block positions, building data, ground tiles and scenery,
 * automap, names), one subrecord per building with exterior and
 * interior record sets, and the block-level ("misc") models and flats.
 *
 * Reference-counted and immutable.  Ported from Daggerfall Unity's
 * BlocksFile / DFBlock.RmbBlockDesc (MIT).
 */
typedef struct _LfRmbBlock LfRmbBlock;

GType
lf_rmb_block_get_type(void) G_GNUC_CONST;

/**
 * lf_rmb_block_new_from_bytes:
 * @bytes: one RMB record of BLOCKS.BSA
 * @name: (nullable): the record name, e.g. "GEMSAA01.RMB", used for
 *   error messages and lf_rmb_block_get_name()
 * @error: return location for a #GError
 *
 * Decodes an RMB record without an archive.
 *
 * Returns: (transfer full) (nullable): the block, or %NULL with
 *   %LF_ERROR_INVALID_DATA when the record is truncated or inconsistent
 */
LfRmbBlock *
lf_rmb_block_new_from_bytes(
	GBytes       *bytes,
	const gchar  *name,
	GError      **error
);

/**
 * lf_rmb_block_ref:
 * @self: an #LfRmbBlock
 *
 * Returns: (transfer full): @self
 */
LfRmbBlock *
lf_rmb_block_ref(LfRmbBlock *self);

/**
 * lf_rmb_block_unref:
 * @self: an #LfRmbBlock
 */
void
lf_rmb_block_unref(LfRmbBlock *self);

/**
 * lf_rmb_block_get_name:
 * @self: an #LfRmbBlock
 *
 * Returns: (transfer none): the record name given at decode time
 */
const gchar *
lf_rmb_block_get_name(LfRmbBlock *self);

/**
 * lf_rmb_block_get_fld_name:
 * @self: an #LfRmbBlock
 *
 * Returns: (transfer none): the name stored in the FLD header
 *   (DFU `FldHeader.Name`, 13 bytes on disk)
 */
const gchar *
lf_rmb_block_get_fld_name(LfRmbBlock *self);

/**
 * lf_rmb_block_get_other_name:
 * @self: an #LfRmbBlock
 * @index: 0 to %LF_RMB_MAX_SUBRECORDS - 1
 *
 * Returns: (transfer none) (nullable): entry @index of the header's
 *   other names table (DFU `FldHeader.OtherNames`), or %NULL when out
 *   of range
 */
const gchar *
lf_rmb_block_get_other_name(
	LfRmbBlock *self,
	guint       index
);

/**
 * lf_rmb_block_get_block_positions:
 * @self: an #LfRmbBlock
 * @n_positions: (out): always %LF_RMB_MAX_SUBRECORDS
 *
 * Returns: (transfer none) (array length=n_positions): the header's
 *   block position table (DFU `FldHeader.BlockPositions`)
 */
const LfRmbBlockPosition *
lf_rmb_block_get_block_positions(
	LfRmbBlock *self,
	guint      *n_positions
);

/**
 * lf_rmb_block_get_building_data:
 * @self: an #LfRmbBlock
 * @n_buildings: (out): always %LF_RMB_MAX_SUBRECORDS
 *
 * Returns: (transfer none) (array length=n_buildings): the header's
 *   building data list (DFU `FldHeader.BuildingDataList`); entries past
 *   the subrecord count are whatever the file holds
 */
const LfRmbBuildingData *
lf_rmb_block_get_building_data(
	LfRmbBlock *self,
	guint      *n_buildings
);

/**
 * lf_rmb_block_get_section2_unknown_data:
 * @self: an #LfRmbBlock
 * @n_values: (out): always %LF_RMB_MAX_SUBRECORDS
 *
 * Returns: (transfer none) (array length=n_values): the header's
 *   unknown section 2 table (DFU `FldHeader.Section2UnknownData`)
 */
const guint32 *
lf_rmb_block_get_section2_unknown_data(
	LfRmbBlock *self,
	guint      *n_values
);

/**
 * lf_rmb_block_get_block_data_sizes:
 * @self: an #LfRmbBlock
 * @n_sizes: (out): always %LF_RMB_MAX_SUBRECORDS
 *
 * Returns: (transfer none) (array length=n_sizes): byte size of each
 *   building subrecord (DFU `FldHeader.BlockDataSizes`)
 */
const gint32 *
lf_rmb_block_get_block_data_sizes(
	LfRmbBlock *self,
	guint      *n_sizes
);

/**
 * lf_rmb_block_get_ground_header:
 * @self: an #LfRmbBlock
 *
 * Returns: (transfer none) (array fixed-size=8): the unknown 8-byte
 *   header of the ground data (DFU `GroundData.Header`)
 */
const guint8 *
lf_rmb_block_get_ground_header(LfRmbBlock *self);

/**
 * lf_rmb_block_get_ground_tiles:
 * @self: an #LfRmbBlock
 * @n_tiles: (out): always 256
 *
 * The tile at column x, row y is element `y * 16 + x` (file order; DFU
 * stores it as `GroundTiles[x, y]`).
 *
 * Returns: (transfer none) (array length=n_tiles): the ground tiles
 */
const LfRmbGroundTile *
lf_rmb_block_get_ground_tiles(
	LfRmbBlock *self,
	guint      *n_tiles
);

/**
 * lf_rmb_block_get_ground_scenery:
 * @self: an #LfRmbBlock
 * @n_cells: (out): always 256
 *
 * Indexed like lf_rmb_block_get_ground_tiles().
 *
 * Returns: (transfer none) (array length=n_cells): the scenery cells
 */
const LfRmbGroundScenery *
lf_rmb_block_get_ground_scenery(
	LfRmbBlock *self,
	guint      *n_cells
);

/**
 * lf_rmb_block_get_automap:
 * @self: an #LfRmbBlock
 * @n_bytes: (out): always 4096
 *
 * Returns: (transfer none) (array length=n_bytes): the 64 x 64 automap,
 *   one palette index per pixel, row-major (DFU `FldHeader.AutoMapData`)
 */
const guint8 *
lf_rmb_block_get_automap(
	LfRmbBlock *self,
	guint      *n_bytes
);

/**
 * lf_rmb_block_copy_automap:
 * @self: an #LfRmbBlock
 * @remove_ground_flats: replace ground flat pixels (0xfb) with 0, as
 *   DFU `BlocksFile.GetBlockAutoMap` does
 * @n_bytes: (out): always 4096
 *
 * Returns: (transfer full) (array length=n_bytes): a copy of the
 *   automap; free with g_free()
 */
guint8 *
lf_rmb_block_copy_automap(
	LfRmbBlock *self,
	gboolean    remove_ground_flats,
	guint      *n_bytes
);

/**
 * lf_rmb_block_get_subrecords:
 * @self: an #LfRmbBlock
 * @n_subrecords: (out): number of buildings (DFU
 *   `FldHeader.NumBlockDataRecords`)
 *
 * Returns: (transfer none) (array length=n_subrecords): the buildings
 */
const LfRmbSubRecord *
lf_rmb_block_get_subrecords(
	LfRmbBlock *self,
	guint      *n_subrecords
);

/**
 * lf_rmb_block_get_models:
 * @self: an #LfRmbBlock
 * @subrecord: a building index
 * @part: exterior or interior
 * @n_records: (out): number of records (0 when @subrecord is out of range)
 *
 * Returns: (transfer none) (array length=n_records) (nullable): the
 *   part's 3D object records (DFU `Block3dObjectRecords`)
 */
const LfRmbModelRecord *
lf_rmb_block_get_models(
	LfRmbBlock     *self,
	guint           subrecord,
	LfRmbBlockPart  part,
	guint          *n_records
);

/**
 * lf_rmb_block_get_flats:
 * @self: an #LfRmbBlock
 * @subrecord: a building index
 * @part: exterior or interior
 * @n_records: (out): number of records (0 when @subrecord is out of range)
 *
 * Returns: (transfer none) (array length=n_records) (nullable): the
 *   part's flat records (DFU `BlockFlatObjectRecords`)
 */
const LfRmbFlatRecord *
lf_rmb_block_get_flats(
	LfRmbBlock     *self,
	guint           subrecord,
	LfRmbBlockPart  part,
	guint          *n_records
);

/**
 * lf_rmb_block_get_section3:
 * @self: an #LfRmbBlock
 * @subrecord: a building index
 * @part: exterior or interior
 * @n_records: (out): number of records (0 when @subrecord is out of range)
 *
 * Returns: (transfer none) (array length=n_records) (nullable): the
 *   part's section 3 records (DFU `BlockSection3Records`)
 */
const LfRmbSection3Record *
lf_rmb_block_get_section3(
	LfRmbBlock     *self,
	guint           subrecord,
	LfRmbBlockPart  part,
	guint          *n_records
);

/**
 * lf_rmb_block_get_people:
 * @self: an #LfRmbBlock
 * @subrecord: a building index
 * @part: exterior or interior
 * @n_records: (out): number of records (0 when @subrecord is out of range)
 *
 * Returns: (transfer none) (array length=n_records) (nullable): the
 *   part's people records (DFU `BlockPeopleRecords`)
 */
const LfRmbPeopleRecord *
lf_rmb_block_get_people(
	LfRmbBlock     *self,
	guint           subrecord,
	LfRmbBlockPart  part,
	guint          *n_records
);

/**
 * lf_rmb_block_get_doors:
 * @self: an #LfRmbBlock
 * @subrecord: a building index
 * @part: exterior or interior
 * @n_records: (out): number of records (0 when @subrecord is out of range)
 *
 * Returns: (transfer none) (array length=n_records) (nullable): the
 *   part's door records (DFU `BlockDoorRecords`)
 */
const LfRmbDoorRecord *
lf_rmb_block_get_doors(
	LfRmbBlock     *self,
	guint           subrecord,
	LfRmbBlockPart  part,
	guint          *n_records
);

/**
 * lf_rmb_block_get_misc_models:
 * @self: an #LfRmbBlock
 * @n_records: (out): number of records
 *
 * Returns: (transfer none) (array length=n_records) (nullable): the
 *   block-level 3D objects outside any building (DFU
 *   `Misc3dObjectRecords`)
 */
const LfRmbModelRecord *
lf_rmb_block_get_misc_models(
	LfRmbBlock *self,
	guint      *n_records
);

/**
 * lf_rmb_block_get_misc_flats:
 * @self: an #LfRmbBlock
 * @n_records: (out): number of records
 *
 * Returns: (transfer none) (array length=n_records) (nullable): the
 *   block-level flats outside any building (DFU `MiscFlatObjectRecords`)
 */
const LfRmbFlatRecord *
lf_rmb_block_get_misc_flats(
	LfRmbBlock *self,
	guint      *n_records
);

/* ------------------------------------------------------------------ */
/* RDB records                                                         */
/* ------------------------------------------------------------------ */

/**
 * LfRdbBlockHeader:
 * @unknown1: unknown
 * @width: object root grid width
 * @height: object root grid height
 * @object_root_offset: offset of the object root list; must equal the
 *   end of the fixed header sections (9532)
 * @unknown2: unknown
 *
 * The 20-byte RDB header (DFU `RdbBlockHeader`).
 */
typedef struct {
	guint32 unknown1;
	guint32 width;
	guint32 height;
	guint32 object_root_offset;
	guint32 unknown2;
} LfRdbBlockHeader;

/**
 * LfRdbModelReference:
 * @model_id: the ARCH3D model id as text (5 bytes on disk, NUL-terminated
 *   here); raw bytes, not validated as UTF-8
 * @model_id_num: @model_id parsed as an unsigned decimal, 0 when it does
 *   not parse (DFU `UInt32.TryParse`)
 * @description: three-letter description such as "DOR" (3 bytes on
 *   disk, NUL-terminated here); unused entries hold non-text bytes
 *   (DFU decodes them as U+FFFD)
 *
 * One of the 750 model references of an RDB block (DFU
 * `RdbModelReference`).  RDB model objects refer to these by
 * `model_index`.
 */
typedef struct {
	gchar   model_id[6];
	guint32 model_id_num;
	gchar   description[4];
} LfRdbModelReference;

/**
 * LfRdbObjectHeader:
 * @unknown_offset: offset of the unknown object linked list
 * @unknown1: unknown
 * @unknown2: unknown
 * @unknown3: unknown
 * @length: length
 * @unknown4: 32 unknown bytes
 * @dagr: the 4-byte "DAGR" tag, NUL-terminated
 * @unknown5: 456 unknown bytes
 *
 * The 512-byte object section header (DFU `RdbObjectHeader`).
 */
typedef struct {
	guint32 unknown_offset;
	guint32 unknown1;
	guint32 unknown2;
	guint32 unknown3;
	guint32 length;
	guint8  unknown4[32];
	gchar   dagr[5];
	guint8  unknown5[456];
} LfRdbObjectHeader;

/**
 * LfRdbUnknownObject:
 * @position: offset of this entry
 * @next: offset of the next entry; the list ends at a negative value
 * @index: entry index (counts down; the first is the list length)
 * @unknown_offset: unknown
 *
 * One entry of the RDB unknown object linked list (DFU
 * `RdbUnknownObject`), 10 bytes on disk.
 */
typedef struct {
	gint32  position;
	gint32  next;
	gint32  index;
	guint32 unknown_offset;
} LfRdbUnknownObject;

/**
 * LfRdbActionResource:
 * @position: offset of the action record (0 when there is none)
 * @axis: DFU `RdbActionAxes` value
 * @duration: duration
 * @magnitude: magnitude
 * @next_object_offset: offset of the object this action triggers, or
 *   negative for none
 * @previous_object_offset: offset of the object whose action targets
 *   this one, or -1 (set while linking, DFU behaviour)
 * @next_object_index: index of the target object in the same root, or
 *   -1 when it is absent or in another root
 * @flags: DFU `RdbActionFlags` value (one byte on disk)
 *
 * An action attached to an RDB model (DFU `RdbActionResource`), 10 bytes
 * on disk.  The linking fields are kept on every object, because a
 * model's action may target a flat or light.
 */
typedef struct {
	gint64  position;
	guint8  axis;
	guint16 duration;
	guint16 magnitude;
	gint32  next_object_offset;
	gint32  previous_object_offset;
	gint32  next_object_index;
	gint    flags;
} LfRdbActionResource;

/**
 * LfRdbModelResource:
 * @x_rotation: rotation about X (divide by %LF_BLOCKS_ROTATION_DIVISOR
 *   for degrees)
 * @y_rotation: rotation about Y
 * @z_rotation: rotation about Z
 * @model_index: index into the block's model reference list
 * @trigger_flag_starting_lock: trigger flags and starting lock value
 * @sound_index: sound index
 * @action_offset: offset of the action record, or <= 0 for none
 * @action_resource: the action (also carries the linking fields)
 *
 * Data of an RDB model object (DFU `RdbModelResource`), 23 bytes on disk.
 */
typedef struct {
	gint32              x_rotation;
	gint32              y_rotation;
	gint32              z_rotation;
	guint16             model_index;
	guint32             trigger_flag_starting_lock;
	guint8              sound_index;
	gint32              action_offset;
	LfRdbActionResource action_resource;
} LfRdbModelResource;

/**
 * LfRdbLightResource:
 * @unknown1: unknown
 * @unknown2: unknown
 * @radius: light radius
 *
 * Data of an RDB light object (DFU `RdbLightResource`), 10 bytes on disk.
 */
typedef struct {
	guint32 unknown1;
	guint32 unknown2;
	guint16 radius;
} LfRdbLightResource;

/**
 * LfRdbFlatResource:
 * @position: offset of the flat record
 * @texture_bitfield: raw texture word, `archive << 7 | record`
 * @texture_archive: TEXTURE.nnn archive (`texture_bitfield >> 7`)
 * @texture_record: record in the archive (`texture_bitfield & 0x7f`)
 * @flags: flags (DFU `RdbFlatGenders` for NPCs)
 * @magnitude: magnitude
 * @sound_index: sound index
 * @faction_or_mobile_id: `magnitude | sound_index << 8`, the faction or
 *   enemy id
 * @next_object_offset: next object offset
 * @action: action byte
 *
 * Data of an RDB flat object (DFU `RdbFlatResource`), 11 bytes on disk.
 *
 * World data may name a custom archive past 511 (up to
 * %LF_RMB_MAX_TEXTURE_ARCHIVE, record up to %LF_RMB_MAX_TEXTURE_RECORD)
 * whose images only a mod's `Textures/<archive>_<record>-<frame>.png`
 * provides; @texture_bitfield is then 0, since the classic word holds
 * 9 bits of archive and 7 of record.
 */
typedef struct {
	gint64  position;
	guint16 texture_bitfield;
	gint    texture_archive;
	gint    texture_record;
	guint16 flags;
	guint8  magnitude;
	guint8  sound_index;
	guint16 faction_or_mobile_id;
	gint32  next_object_offset;
	guint8  action;
} LfRdbFlatResource;

/**
 * LfRdbResources:
 * @model_resource: valid when the object type is model
 * @light_resource: valid when the object type is light
 * @flat_resource: valid when the object type is flat
 *
 * The type-specific data of an RDB object (DFU `RdbResources`).  Only
 * the member matching #LfRdbObject.type is filled in; the others are
 * zero, except that `model_resource.action_resource` holds the action
 * linking fields for every object type.
 */
typedef struct {
	LfRdbModelResource model_resource;
	LfRdbLightResource light_resource;
	LfRdbFlatResource  flat_resource;
} LfRdbResources;

/**
 * LfRdbObject:
 * @position: offset of the object inside the block record
 * @next: offset of the next object in the root's list (negative ends it)
 * @previous: offset of the previous object
 * @index: index of the object in its root's list
 * @x_pos: position X, Daggerfall units
 * @y_pos: position Y (Daggerfall Y points down)
 * @z_pos: position Z
 * @type: model, light or flat
 * @resource_offset: offset of the type-specific data
 * @resources: the type-specific data
 *
 * One object of an RDB block (DFU `RdbObject`), 25 bytes on disk plus
 * its resource.
 */
typedef struct {
	gint32            position;
	gint32            next;
	gint32            previous;
	gint              index;
	gint32            x_pos;
	gint32            y_pos;
	gint32            z_pos;
	LfRdbResourceType type;
	guint32           resource_offset;
	LfRdbResources    resources;
} LfRdbObject;

#define LF_TYPE_RDB_BLOCK (lf_rdb_block_get_type())

/**
 * LfRdbBlock:
 *
 * A decoded RDB (dungeon block) record: header, 750 model references,
 * the object section header, the unknown object list, and a
 * width x height grid of object roots, each holding a linked list of
 * model, light and flat objects.
 *
 * Reference-counted and immutable.  Ported from Daggerfall Unity's
 * BlocksFile / DFBlock.RdbBlockDesc (MIT), including its FixRdbData
 * corrections for a handful of shipped dungeon blocks.
 */
typedef struct _LfRdbBlock LfRdbBlock;

GType
lf_rdb_block_get_type(void) G_GNUC_CONST;

/**
 * lf_rdb_block_new_from_bytes:
 * @bytes: one RDB record of BLOCKS.BSA
 * @name: (nullable): the record name, e.g. "N0000071.RDB"
 * @bsa_index: the record's index in BLOCKS.BSA, or -1
 * @error: return location for a #GError
 *
 * Decodes an RDB record without an archive.  When @bsa_index and @name
 * identify one of the blocks Daggerfall Unity corrects (N0000022,
 * N0000023, N0000035, N0000052, N0000071, W0000009, W0000018, W0000020
 * at their shipped indices), the correction is applied; fixes whose
 * target objects do not exist are skipped.  Pass -1 to decode the
 * record exactly as stored.
 *
 * Returns: (transfer full) (nullable): the block, or %NULL with
 *   %LF_ERROR_INVALID_DATA when the record is truncated or inconsistent
 */
LfRdbBlock *
lf_rdb_block_new_from_bytes(
	GBytes       *bytes,
	const gchar  *name,
	gint          bsa_index,
	GError      **error
);

/**
 * lf_rdb_block_ref:
 * @self: an #LfRdbBlock
 *
 * Returns: (transfer full): @self
 */
LfRdbBlock *
lf_rdb_block_ref(LfRdbBlock *self);

/**
 * lf_rdb_block_unref:
 * @self: an #LfRdbBlock
 */
void
lf_rdb_block_unref(LfRdbBlock *self);

/**
 * lf_rdb_block_get_name:
 * @self: an #LfRdbBlock
 *
 * Returns: (transfer none): the record name given at decode time
 */
const gchar *
lf_rdb_block_get_name(LfRdbBlock *self);

/**
 * lf_rdb_block_get_header:
 * @self: an #LfRdbBlock
 *
 * Returns: (transfer none): the block header
 */
const LfRdbBlockHeader *
lf_rdb_block_get_header(LfRdbBlock *self);

/**
 * lf_rdb_block_get_object_header:
 * @self: an #LfRdbBlock
 *
 * Returns: (transfer none): the object section header
 */
const LfRdbObjectHeader *
lf_rdb_block_get_object_header(LfRdbBlock *self);

/**
 * lf_rdb_block_get_model_references:
 * @self: an #LfRdbBlock
 * @n_references: (out): always %LF_RDB_MODEL_REFERENCE_COUNT
 *
 * Returns: (transfer none) (array length=n_references): the model
 *   reference list (DFU `ModelReferenceList`)
 */
const LfRdbModelReference *
lf_rdb_block_get_model_references(
	LfRdbBlock *self,
	guint      *n_references
);

/**
 * lf_rdb_block_get_model_data:
 * @self: an #LfRdbBlock
 * @n_values: (out): always %LF_RDB_MODEL_REFERENCE_COUNT
 *
 * Returns: (transfer none) (array length=n_values): the unknown 32-bit
 *   value stored per model reference (DFU `ModelDataList`)
 */
const guint32 *
lf_rdb_block_get_model_data(
	LfRdbBlock *self,
	guint      *n_values
);

/**
 * lf_rdb_block_get_unknown_objects:
 * @self: an #LfRdbBlock
 * @n_objects: (out): number of entries
 *
 * The entries of the unknown linked list, excluding its terminating
 * entry (DFU `UnknownObjectList`, without the unused trailing slots).
 *
 * Returns: (transfer none) (array length=n_objects) (nullable): the list
 */
const LfRdbUnknownObject *
lf_rdb_block_get_unknown_objects(
	LfRdbBlock *self,
	guint      *n_objects
);

/**
 * lf_rdb_block_get_root_count:
 * @self: an #LfRdbBlock
 *
 * Returns: number of object roots (header width x height)
 */
guint
lf_rdb_block_get_root_count(LfRdbBlock *self);

/**
 * lf_rdb_block_get_root_offset:
 * @self: an #LfRdbBlock
 * @root: a root index
 *
 * Returns: the root's list offset (DFU `RootOffset`), negative for an
 *   empty root, or -1 when @root is out of range
 */
gint32
lf_rdb_block_get_root_offset(
	LfRdbBlock *self,
	guint       root
);

/**
 * lf_rdb_block_get_objects:
 * @self: an #LfRdbBlock
 * @root: a root index
 * @n_objects: (out): number of objects (0 for an empty or out of
 *   range root)
 *
 * Returns: (transfer none) (array length=n_objects) (nullable): the
 *   root's objects in list order (DFU `RdbObjects`)
 */
const LfRdbObject *
lf_rdb_block_get_objects(
	LfRdbBlock *self,
	guint       root,
	guint      *n_objects
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfRmbBlock, lf_rmb_block_unref)
G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfRdbBlock, lf_rdb_block_unref)

G_END_DECLS

#endif /* LF_BLOCK_H */
