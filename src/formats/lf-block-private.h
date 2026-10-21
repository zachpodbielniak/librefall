/*
 * lf-block-private.h - the decoded block records' layout, for the readers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  lf-block.c decodes BLOCKS.BSA
 * records into these structs; the world-data replacement layer
 * (src/worlddata/, M9 U9.5) builds the same structs from Daggerfall
 * Unity's world-data JSON and copies classic blocks to lay building
 * overrides on them.  Everything else reads blocks through the getters
 * of lf-block.h.
 */

#ifndef LF_BLOCK_PRIVATE_H
#define LF_BLOCK_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

#define RMB_TILE_COUNT    (LF_RMB_TILES_PER_BLOCK * LF_RMB_TILES_PER_BLOCK)
#define RMB_AUTOMAP_BYTES (LF_RMB_AUTOMAP_SIZE * LF_RMB_AUTOMAP_SIZE)

typedef struct {
	GArray *models;     /* LfRmbModelRecord */
	GArray *flats;      /* LfRmbFlatRecord */
	GArray *section3;   /* LfRmbSection3Record */
	GArray *people;     /* LfRmbPeopleRecord */
	GArray *doors;      /* LfRmbDoorRecord */
} RmbPart;

struct _LfRmbBlock {
	gint                ref_count;
	gchar              *name;

	/* FLD header */
	guint8              num_block_data_records;   /* at most LF_RMB_MAX_SUBRECORDS */
	guint16             num_misc_3d_object_records;   /* byte on disk, LF_RMB_MAX_RECORDS in world data */
	guint16             num_misc_flat_object_records;
	LfRmbBlockPosition  block_positions[LF_RMB_MAX_SUBRECORDS];
	LfRmbBuildingData   building_data[LF_RMB_MAX_SUBRECORDS];
	guint32             section2_unknown_data[LF_RMB_MAX_SUBRECORDS];
	gint32              block_data_sizes[LF_RMB_MAX_SUBRECORDS];
	guint8              ground_header[LF_RMB_GROUND_HEADER_SIZE];
	LfRmbGroundTile     ground_tiles[RMB_TILE_COUNT];
	LfRmbGroundScenery  ground_scenery[RMB_TILE_COUNT];
	guint8              automap[RMB_AUTOMAP_BYTES];
	gchar              *fld_name;
	gchar              *other_names[LF_RMB_MAX_SUBRECORDS];

	/* buildings: subrecords[i] owns parts[2 * i + part] */
	GArray             *subrecords;   /* LfRmbSubRecord */
	RmbPart            *parts;

	/* block-level records */
	GArray             *misc_models;  /* LfRmbModelRecord */
	GArray             *misc_flats;   /* LfRmbFlatRecord */
};

typedef struct {
	gint32  root_offset;
	GArray *objects;   /* LfRdbObject, NULL for an empty root */
} RdbRoot;

struct _LfRdbBlock {
	gint                 ref_count;
	gchar               *name;

	LfRdbBlockHeader     header;
	LfRdbModelReference  model_references[LF_RDB_MODEL_REFERENCE_COUNT];
	guint32              model_data[LF_RDB_MODEL_REFERENCE_COUNT];
	LfRdbObjectHeader    object_header;
	GArray              *unknown_objects;   /* LfRdbUnknownObject */
	guint                n_roots;
	RdbRoot             *roots;
};

/*
 * lf_rmb_block_new_empty:
 * A block named @name with no subrecords, no misc records and a zeroed
 * header (reference count 1).
 */
G_GNUC_INTERNAL LfRmbBlock *
lf_rmb_block_new_empty(const gchar *name);

/*
 * lf_rmb_block_set_subrecord_count:
 * Gives a block that has none yet @count subrecords (zeroed) with empty
 * exterior and interior record sets.  @count is at most
 * LF_RMB_MAX_SUBRECORDS.
 */
G_GNUC_INTERNAL void
lf_rmb_block_set_subrecord_count(
	LfRmbBlock *self,
	guint       count
);

/* the record set @part of subrecord @subrecord (in range) */
G_GNUC_INTERNAL RmbPart *
lf_rmb_block_get_part(
	LfRmbBlock     *self,
	guint           subrecord,
	LfRmbBlockPart  part
);

/* replaces every array of @dst with copies of @src's */
G_GNUC_INTERNAL void
lf_rmb_part_copy_into(
	RmbPart       *dst,
	const RmbPart *src
);

/*
 * lf_rmb_block_copy:
 * A deep copy of @src (reference count 1), named @name, or @src's name
 * when @name is NULL.
 */
G_GNUC_INTERNAL LfRmbBlock *
lf_rmb_block_copy(
	LfRmbBlock  *src,
	const gchar *name
);

/*
 * lf_rdb_block_new_empty:
 * A block named @name with no roots and zeroed tables (reference count
 * 1); the caller allocates roots with g_new0(RdbRoot, n).
 */
G_GNUC_INTERNAL LfRdbBlock *
lf_rdb_block_new_empty(const gchar *name);

G_END_DECLS

#endif /* LF_BLOCK_PRIVATE_H */
