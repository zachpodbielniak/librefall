/*
 * lf-bsa-file.h - Daggerfall BSA archive reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BSA_FILE_H
#define LF_BSA_FILE_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LfBsaDirectoryType:
 * @LF_BSA_DIRECTORY_NAME: records are named (e.g. "GEMSAA01.RMB")
 * @LF_BSA_DIRECTORY_NUMBER: records are numbered (e.g. ARCH3D model ids)
 *
 * The two directory layouts of a BSA archive.  The values are the
 * on-disk type codes.
 */
typedef enum {
	LF_BSA_DIRECTORY_NAME = 0x0100,
	LF_BSA_DIRECTORY_NUMBER = 0x0200
} LfBsaDirectoryType;

GType lf_bsa_directory_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BSA_DIRECTORY_TYPE (lf_bsa_directory_type_get_type())

#define LF_TYPE_BSA_FILE (lf_bsa_file_get_type())

G_DECLARE_FINAL_TYPE(LfBsaFile, lf_bsa_file, LF, BSA_FILE, GObject)

/**
 * LfBsaFile:
 *
 * A read-only view of a BSA archive (ARCH3D.BSA, BLOCKS.BSA, MAPS.BSA,
 * MONSTER.BSA, DAGGER.SND, ...).
 *
 * Layout: a 4-byte header (record count, directory type), the records'
 * data back to back, and a directory at the end of the file holding,
 * per record, either a 14-byte name + 32-bit size (name directories) or
 * a 32-bit id + 32-bit size (number directories).
 *
 * Record data is returned as #GBytes slices of the archive, without
 * copying.  Ported from Daggerfall Unity's BsaFile (MIT).
 */

/**
 * lf_bsa_file_new_from_bytes:
 * @bytes: the whole archive
 * @name: (nullable): a name for error messages, e.g. "BLOCKS.BSA"
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the archive, or %NULL with
 *   %LF_ERROR_INVALID_DATA when the header or directory is malformed
 */
LfBsaFile *
lf_bsa_file_new_from_bytes(
	GBytes       *bytes,
	const gchar  *name,
	GError      **error
);

/**
 * lf_bsa_file_new_from_file:
 * @path: path to a BSA file
 * @error: return location for a #GError
 *
 * Maps the file read-only.
 *
 * Returns: (transfer full) (nullable): the archive, or %NULL
 */
LfBsaFile *
lf_bsa_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_bsa_file_get_name:
 * @self: an #LfBsaFile
 *
 * Returns: (transfer none): the archive name given at load time
 */
const gchar *
lf_bsa_file_get_name(LfBsaFile *self);

/**
 * lf_bsa_file_get_directory_type:
 * @self: an #LfBsaFile
 *
 * Returns: the directory layout
 */
LfBsaDirectoryType
lf_bsa_file_get_directory_type(LfBsaFile *self);

/**
 * lf_bsa_file_get_count:
 * @self: an #LfBsaFile
 *
 * Returns: the number of records
 */
guint
lf_bsa_file_get_count(LfBsaFile *self);

/**
 * lf_bsa_file_get_record_name:
 * @self: an #LfBsaFile
 * @index: a record index
 *
 * For number directories the name is the decimal id.
 *
 * Returns: (transfer none) (nullable): the name, or %NULL when @index
 *   is out of range
 */
const gchar *
lf_bsa_file_get_record_name(
	LfBsaFile *self,
	guint      index
);

/**
 * lf_bsa_file_get_record_id:
 * @self: an #LfBsaFile
 * @index: a record index
 *
 * Returns: the record id (number directories), or 0
 */
guint32
lf_bsa_file_get_record_id(
	LfBsaFile *self,
	guint      index
);

/**
 * lf_bsa_file_get_record_size:
 * @self: an #LfBsaFile
 * @index: a record index
 *
 * Returns: the record size in bytes, or 0 when out of range
 */
gsize
lf_bsa_file_get_record_size(
	LfBsaFile *self,
	guint      index
);

/**
 * lf_bsa_file_get_record:
 * @self: an #LfBsaFile
 * @index: a record index
 *
 * Returns: (transfer full) (nullable): the record data, or %NULL when
 *   @index is out of range
 */
GBytes *
lf_bsa_file_get_record(
	LfBsaFile *self,
	guint      index
);

/**
 * lf_bsa_file_find_by_name:
 * @self: an #LfBsaFile
 * @name: a record name, compared without regard to ASCII case
 * @out_index: (out) (optional): the record index
 *
 * Returns: %TRUE when found
 */
gboolean
lf_bsa_file_find_by_name(
	LfBsaFile   *self,
	const gchar *name,
	guint       *out_index
);

/**
 * lf_bsa_file_find_by_id:
 * @self: an #LfBsaFile
 * @id: a record id (number directories)
 * @out_index: (out) (optional): the record index
 *
 * Returns: %TRUE when found
 */
gboolean
lf_bsa_file_find_by_id(
	LfBsaFile *self,
	guint32    id,
	guint     *out_index
);

G_END_DECLS

#endif /* LF_BSA_FILE_H */
