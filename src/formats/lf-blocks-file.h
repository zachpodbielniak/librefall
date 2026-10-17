/*
 * lf-blocks-file.h - BLOCKS.BSA city and dungeon block archive reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BLOCKS_FILE_H
#define LF_BLOCKS_FILE_H

#include <gio/gio.h>
#include "lf-types.h"
#include "formats/lf-bsa-file.h"
#include "formats/lf-block.h"

G_BEGIN_DECLS

/**
 * LF_BLOCKS_ROTATION_DIVISOR:
 *
 * Divides a stored block rotation to give degrees (DFU
 * `BlocksFile.RotationDivisor`; 2048 units per full turn).
 */
#define LF_BLOCKS_ROTATION_DIVISOR (5.68888888888889f)

/**
 * LF_BLOCKS_RMB_DIMENSION:
 *
 * Side length of an RMB block in Daggerfall units (DFU `RMBDimension`).
 */
#define LF_BLOCKS_RMB_DIMENSION (4096.0f)

/**
 * LF_BLOCKS_TILE_DIMENSION:
 *
 * Side length of one RMB ground tile in Daggerfall units (DFU
 * `TileDimension`).
 */
#define LF_BLOCKS_TILE_DIMENSION (256.0f)

/**
 * LF_BLOCKS_RDB_DIMENSION:
 *
 * Side length of an RDB block in Daggerfall units (DFU `RDBDimension`).
 */
#define LF_BLOCKS_RDB_DIMENSION (2048.0f)

/**
 * LF_BLOCKS_SCALE_DIVISOR:
 *
 * Divides stored model scales (DFU `ScaleDivisor`).
 */
#define LF_BLOCKS_SCALE_DIVISOR (256.0f)

/**
 * LF_BLOCKS_RDI_SIZE:
 *
 * Bytes of an RDI record that DFU reads.
 */
#define LF_BLOCKS_RDI_SIZE (512)

/**
 * LfBlockType:
 * @LF_BLOCK_TYPE_UNKNOWN: the name has no recognised extension
 * @LF_BLOCK_TYPE_RMB: a city block (".RMB")
 * @LF_BLOCK_TYPE_RDB: a dungeon block (".RDB")
 * @LF_BLOCK_TYPE_RDI: an RDI record (".RDI"), 512 bytes of unknown data
 *
 * The kind of a BLOCKS.BSA record, derived from its name (DFU
 * `DFBlock.BlockTypes`).
 */
typedef enum {
	LF_BLOCK_TYPE_UNKNOWN,
	LF_BLOCK_TYPE_RMB,
	LF_BLOCK_TYPE_RDB,
	LF_BLOCK_TYPE_RDI
} LfBlockType;

GType lf_block_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BLOCK_TYPE (lf_block_type_get_type())

/**
 * lf_block_type_from_name:
 * @block_name: a record name such as "GEMSAA01.RMB"
 *
 * Classifies a record by its extension, ignoring ASCII case.
 *
 * Returns: the block type
 */
LfBlockType
lf_block_type_from_name(const gchar *block_name);

#define LF_TYPE_BLOCKS_FILE (lf_blocks_file_get_type())

G_DECLARE_FINAL_TYPE(LfBlocksFile, lf_blocks_file, LF, BLOCKS_FILE, GObject)

/**
 * LfBlocksFile:
 *
 * The block archive BLOCKS.BSA: a name-directory BSA holding RMB city
 * blocks, RDB dungeon blocks and RDI records.  Blocks are decoded on
 * request into #LfRmbBlock and #LfRdbBlock and cached, so repeated
 * requests return the same (immutable) block.  RDB blocks get Daggerfall
 * Unity's FixRdbData corrections.
 *
 * Thread-safe: the cache is guarded by a mutex.
 *
 * Ported from Daggerfall Unity's BlocksFile (MIT).
 */

/**
 * lf_blocks_file_new_from_bytes:
 * @bytes: the whole BLOCKS.BSA
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the archive, or %NULL with
 *   %LF_ERROR_INVALID_DATA when the BSA is malformed or does not use a
 *   name directory
 */
LfBlocksFile *
lf_blocks_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_blocks_file_new_from_file:
 * @path: path to BLOCKS.BSA
 * @error: return location for a #GError
 *
 * Maps the file read-only.
 *
 * Returns: (transfer full) (nullable): the archive, or %NULL
 */
LfBlocksFile *
lf_blocks_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_blocks_file_get_bsa:
 * @self: an #LfBlocksFile
 *
 * Returns: (transfer none): the underlying archive
 */
LfBsaFile *
lf_blocks_file_get_bsa(LfBlocksFile *self);

/**
 * lf_blocks_file_get_count:
 * @self: an #LfBlocksFile
 *
 * Returns: the number of records
 */
guint
lf_blocks_file_get_count(LfBlocksFile *self);

/**
 * lf_blocks_file_get_block_name:
 * @self: an #LfBlocksFile
 * @index: a record index
 *
 * Returns: (transfer none) (nullable): the record name, or %NULL when
 *   @index is out of range
 */
const gchar *
lf_blocks_file_get_block_name(
	LfBlocksFile *self,
	guint         index
);

/**
 * lf_blocks_file_find_block:
 * @self: an #LfBlocksFile
 * @name: a record name, compared without regard to ASCII case
 * @out_index: (out) (optional): the record index
 *
 * Returns: %TRUE when found
 */
gboolean
lf_blocks_file_find_block(
	LfBlocksFile *self,
	const gchar  *name,
	guint        *out_index
);

/**
 * lf_blocks_file_check_name:
 * @self: an #LfBlocksFile
 * @name: a block name
 *
 * Resolves a block name the way DFU `BlocksFile.CheckName` does: a name
 * that exists is returned as stored; otherwise the last block whose
 * name shares the first 4 and last 6 characters of @name is returned
 * (DFU `SearchAlternateRMBName`, used for location blocks whose
 * variant letter does not exist).  Comparisons ignore ASCII case.
 *
 * Returns: (transfer none) (nullable): the stored name of the resolved
 *   block, or %NULL when nothing matches (or @name is shorter than 6
 *   characters)
 */
const gchar *
lf_blocks_file_check_name(
	LfBlocksFile *self,
	const gchar  *name
);

/**
 * lf_blocks_file_get_block_type:
 * @self: an #LfBlocksFile
 * @index: a record index
 *
 * Returns: the record type, %LF_BLOCK_TYPE_UNKNOWN when @index is out
 *   of range
 */
LfBlockType
lf_blocks_file_get_block_type(
	LfBlocksFile *self,
	guint         index
);

/**
 * lf_blocks_file_get_rmb:
 * @self: an #LfBlocksFile
 * @index: a record index
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the decoded city block, or %NULL
 *   with %LF_ERROR_NOT_FOUND (bad index), %LF_ERROR_UNSUPPORTED (not an
 *   RMB record) or %LF_ERROR_INVALID_DATA (malformed record)
 */
LfRmbBlock *
lf_blocks_file_get_rmb(
	LfBlocksFile  *self,
	guint          index,
	GError       **error
);

/**
 * lf_blocks_file_get_rdb:
 * @self: an #LfBlocksFile
 * @index: a record index
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the decoded dungeon block, or
 *   %NULL with %LF_ERROR_NOT_FOUND, %LF_ERROR_UNSUPPORTED or
 *   %LF_ERROR_INVALID_DATA
 */
LfRdbBlock *
lf_blocks_file_get_rdb(
	LfBlocksFile  *self,
	guint          index,
	GError       **error
);

/**
 * lf_blocks_file_get_rdi:
 * @self: an #LfBlocksFile
 * @index: a record index
 * @error: return location for a #GError
 *
 * Returns the RDI record's raw data: its first %LF_BLOCKS_RDI_SIZE bytes,
 * or fewer when the record is shorter (DFU `ReadBytes(512)`).
 *
 * Returns: (transfer full) (nullable): the data, or %NULL with
 *   %LF_ERROR_NOT_FOUND or %LF_ERROR_UNSUPPORTED
 */
GBytes *
lf_blocks_file_get_rdi(
	LfBlocksFile  *self,
	guint          index,
	GError       **error
);

/**
 * lf_blocks_file_set_world_data:
 * @self: an #LfBlocksFile
 * @world_data: (nullable): the world-data overrides to serve, or %NULL
 *   for BLOCKS.BSA alone
 *
 * Serves @self through @world_data (M9 U9.5): blocks an override adds
 * are found by name and get indices past lf_blocks_file_get_count(),
 * lf_blocks_file_get_rmb() returns lf_world_data_resolve_rmb()'s block
 * and lf_blocks_file_get_rdb() an RDB override when there is one.  The
 * decoded-block caches are dropped now and whenever @world_data changes.
 */
void
lf_blocks_file_set_world_data(
	LfBlocksFile *self,
	LfWorldData  *world_data
);

/**
 * lf_blocks_file_get_world_data:
 * @self: an #LfBlocksFile
 *
 * Returns: (transfer none) (nullable): the attached overrides
 */
LfWorldData *
lf_blocks_file_get_world_data(LfBlocksFile *self);

G_END_DECLS

#endif /* LF_BLOCKS_FILE_H */
