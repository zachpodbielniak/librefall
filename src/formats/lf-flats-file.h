/*
 * lf-flats-file.h - Daggerfall FLATS.CFG reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FLATS_FILE_H
#define LF_FLATS_FILE_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

#define LF_TYPE_FLAT_DATA (lf_flat_data_get_type())

/**
 * LfFlatData:
 * @archive: texture archive of the flat (TEXTURE.nnn)
 * @record: record within the archive
 * @caption: the description shown for the flat (e.g. "a young lady")
 * @gender: "1" male, "2" female; a leading "?" means classic hid the
 *   flat in ChildGard mode
 * @unknown2: undocumented value
 * @unknown3: undocumented value
 * @face_index: portrait index into TFAC00I0.RCI
 *
 * One FLATS.CFG definition.  A boxed type.
 */
typedef struct {
	gint   archive;
	gint   record;
	gchar *caption;
	gchar *gender;
	gint   unknown2;
	gint   unknown3;
	gint   face_index;
} LfFlatData;

GType
lf_flat_data_get_type(void) G_GNUC_CONST;

/**
 * lf_flat_data_copy:
 * @data: an #LfFlatData
 *
 * Returns: (transfer full): a deep copy
 */
LfFlatData *
lf_flat_data_copy(const LfFlatData *data);

/**
 * lf_flat_data_free:
 * @data: (nullable): an #LfFlatData
 */
void
lf_flat_data_free(LfFlatData *data);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfFlatData, lf_flat_data_free)

#define LF_TYPE_FLATS_FILE (lf_flats_file_get_type())

G_DECLARE_FINAL_TYPE(LfFlatsFile, lf_flats_file, LF, FLATS_FILE, GObject)

/**
 * LfFlatsFile:
 *
 * FLATS.CFG: a text file of blank-line separated six-line blocks
 * describing billboard flats (mostly people): "archive record",
 * caption, gender, two unknown numbers and a face index.  When an
 * archive/record pair is defined twice the first block wins.
 *
 * Ported from Daggerfall Unity's FlatsFile (MIT).
 */

/**
 * lf_flats_file_new_from_bytes:
 * @bytes: the file contents (UTF-8 or ASCII text)
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the flat table, or %NULL with
 *   %LF_ERROR_INVALID_DATA when a block is short or holds a bad number
 */
LfFlatsFile *
lf_flats_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_flats_file_new_from_file:
 * @path: path to FLATS.CFG
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the flat table, or %NULL
 */
LfFlatsFile *
lf_flats_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_flats_file_flat_id:
 * @archive: a texture archive
 * @record: a record (0-127)
 *
 * Returns: the flat id, (archive << 7) + record
 */
gint
lf_flats_file_flat_id(
	gint archive,
	gint record
);

/**
 * lf_flats_file_reverse_flat_id:
 * @flat_id: a flat id
 * @archive: (out) (optional): the archive, flat_id >> 7
 * @record: (out) (optional): the record, flat_id & 0x7f
 */
void
lf_flats_file_reverse_flat_id(
	gint  flat_id,
	gint *archive,
	gint *record
);

/**
 * lf_flats_file_get_count:
 * @self: an #LfFlatsFile
 *
 * Returns: the number of distinct flats
 */
guint
lf_flats_file_get_count(LfFlatsFile *self);

/**
 * lf_flats_file_get_flat:
 * @self: an #LfFlatsFile
 * @index: an index below lf_flats_file_get_count(), in file order
 *
 * Returns: (transfer none) (nullable): the flat, or %NULL when out of
 *   range
 */
const LfFlatData *
lf_flats_file_get_flat(
	LfFlatsFile *self,
	guint        index
);

/**
 * lf_flats_file_lookup:
 * @self: an #LfFlatsFile
 * @archive: a texture archive
 * @record: a record within it
 *
 * Returns: (transfer none) (nullable): the flat, or %NULL when it is
 *   not defined
 */
const LfFlatData *
lf_flats_file_lookup(
	LfFlatsFile *self,
	gint         archive,
	gint         record
);

G_END_DECLS

#endif /* LF_FLATS_FILE_H */
