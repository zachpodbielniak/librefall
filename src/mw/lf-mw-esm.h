/*
 * lf-mw-esm.h - Morrowind (TES3) plugin files: .esm / .esp records
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MW_ESM_H
#define LF_MW_ESM_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_MW_RECORD_FLAG_DELETED:
 *
 * Record header flag of a record a plugin deletes.
 */
#define LF_MW_RECORD_FLAG_DELETED (0x00000020u)

/**
 * LF_MW_RECORD_FLAG_PERSISTENT:
 *
 * Record header flag of a persistent reference.
 */
#define LF_MW_RECORD_FLAG_PERSISTENT (0x00000400u)

#define LF_TYPE_MW_RECORD (lf_mw_record_get_type())

/**
 * LfMwRecord:
 *
 * One record of a TES3 plugin: a four-character type ("NPC_", "ARMO"),
 * header flags, and a chain of subrecords (four-character type, 32-bit
 * size, data).  The record keeps a reference to the plugin's bytes and
 * hands out subrecord data as #GBytes slices.
 *
 * Reference-counted and immutable.
 */
typedef struct _LfMwRecord LfMwRecord;

GType
lf_mw_record_get_type(void) G_GNUC_CONST;

/**
 * lf_mw_record_ref:
 * @self: an #LfMwRecord
 *
 * Returns: (transfer full): @self
 */
LfMwRecord *
lf_mw_record_ref(LfMwRecord *self);

/**
 * lf_mw_record_unref:
 * @self: an #LfMwRecord
 */
void
lf_mw_record_unref(LfMwRecord *self);

/**
 * lf_mw_record_get_type_name:
 * @self: an #LfMwRecord
 *
 * Returns: (transfer none): the four-character type, e.g. "WEAP"
 */
const gchar *
lf_mw_record_get_type_name(LfMwRecord *self);

/**
 * lf_mw_record_get_flags:
 * @self: an #LfMwRecord
 *
 * Returns: the header flags (%LF_MW_RECORD_FLAG_DELETED, ...)
 */
guint32
lf_mw_record_get_flags(LfMwRecord *self);

/**
 * lf_mw_record_get_offset:
 * @self: an #LfMwRecord
 *
 * Returns: the record header's offset in the plugin file
 */
gsize
lf_mw_record_get_offset(LfMwRecord *self);

/**
 * lf_mw_record_get_id:
 * @self: an #LfMwRecord
 *
 * The record's editor id: the NAME subrecord, or INAM for dialogue
 * responses, or the INDX number for skills and magic effects.
 *
 * Returns: (transfer none) (nullable): the id, or %NULL when the record
 *   type has none (LAND, PGRD, ...)
 */
const gchar *
lf_mw_record_get_id(LfMwRecord *self);

/**
 * lf_mw_record_is_deleted:
 * @self: an #LfMwRecord
 *
 * Returns: %TRUE when the deleted flag is set or a DELE subrecord exists
 */
gboolean
lf_mw_record_is_deleted(LfMwRecord *self);

/**
 * lf_mw_record_get_subrecord_count:
 * @self: an #LfMwRecord
 *
 * Returns: the number of subrecords
 */
guint
lf_mw_record_get_subrecord_count(LfMwRecord *self);

/**
 * lf_mw_record_get_subrecord_type:
 * @self: an #LfMwRecord
 * @index: a subrecord index
 *
 * Returns: (transfer none) (nullable): its four-character type
 */
const gchar *
lf_mw_record_get_subrecord_type(
	LfMwRecord *self,
	guint       index
);

/**
 * lf_mw_record_get_subrecord_data:
 * @self: an #LfMwRecord
 * @index: a subrecord index
 *
 * Returns: (transfer full) (nullable): its data
 */
GBytes *
lf_mw_record_get_subrecord_data(
	LfMwRecord *self,
	guint       index
);

/**
 * lf_mw_record_find_subrecord:
 * @self: an #LfMwRecord
 * @type: a four-character subrecord type
 *
 * Returns: the index of the first subrecord of @type, or -1
 */
gint
lf_mw_record_find_subrecord(
	LfMwRecord  *self,
	const gchar *type
);

/**
 * lf_mw_record_get_data:
 * @self: an #LfMwRecord
 * @type: a four-character subrecord type
 *
 * Returns: (transfer full) (nullable): the data of the first subrecord
 *   of @type, or %NULL
 */
GBytes *
lf_mw_record_get_data(
	LfMwRecord  *self,
	const gchar *type
);

/**
 * lf_mw_record_dup_string:
 * @self: an #LfMwRecord
 * @type: a four-character subrecord type holding text
 *
 * Reads a string subrecord (NUL-terminated or not; the text ends at the
 * first NUL).  Plugin text is Windows-1252 and is converted to UTF-8.
 *
 * Returns: (transfer full) (nullable): the text, or %NULL when absent
 */
gchar *
lf_mw_record_dup_string(
	LfMwRecord  *self,
	const gchar *type
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMwRecord, lf_mw_record_unref)

#define LF_TYPE_MW_ESM (lf_mw_esm_get_type())

G_DECLARE_FINAL_TYPE(LfMwEsm, lf_mw_esm, LF, MW_ESM, GObject)

/**
 * LfMwEsm:
 *
 * A TES3 plugin (.esm master, .esp plugin), read from the public
 * description of the format.  The first record must be "TES3" with a
 * 300-byte HEDR (version, file type, author, description, record
 * count) and the MAST/DATA pairs naming the masters it depends on.
 *
 * Loading indexes every record and validates every subrecord chain, so
 * a truncated or corrupted plugin fails with %LF_ERROR_INVALID_DATA
 * instead of misreading later.  Typed views of the records the engine
 * uses live in lf-mw-records.h.
 */

/**
 * lf_mw_esm_new_from_bytes:
 * @bytes: the whole plugin
 * @name: (nullable): a name for error messages
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the plugin, or %NULL
 */
LfMwEsm *
lf_mw_esm_new_from_bytes(
	GBytes       *bytes,
	const gchar  *name,
	GError      **error
);

/**
 * lf_mw_esm_new_from_file:
 * @path: a .esm or .esp file
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the plugin, or %NULL
 */
LfMwEsm *
lf_mw_esm_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_mw_esm_get_version:
 * @self: an #LfMwEsm
 *
 * Returns: the HEDR version (1.2 or 1.3 for the shipped masters)
 */
gfloat
lf_mw_esm_get_version(LfMwEsm *self);

/**
 * lf_mw_esm_get_file_type:
 * @self: an #LfMwEsm
 *
 * Returns: the HEDR file type: 0 plugin, 1 master, 32 saved game
 */
guint32
lf_mw_esm_get_file_type(LfMwEsm *self);

/**
 * lf_mw_esm_get_author:
 * @self: an #LfMwEsm
 *
 * Returns: (transfer none): the author field (UTF-8)
 */
const gchar *
lf_mw_esm_get_author(LfMwEsm *self);

/**
 * lf_mw_esm_get_description:
 * @self: an #LfMwEsm
 *
 * Returns: (transfer none): the description field (UTF-8)
 */
const gchar *
lf_mw_esm_get_description(LfMwEsm *self);

/**
 * lf_mw_esm_get_masters:
 * @self: an #LfMwEsm
 *
 * Returns: (transfer none) (array zero-terminated=1): the masters this
 *   plugin depends on, in order
 */
const gchar * const *
lf_mw_esm_get_masters(LfMwEsm *self);

/**
 * lf_mw_esm_get_record_count:
 * @self: an #LfMwEsm
 *
 * Returns: the number of records, the TES3 header record included
 */
guint
lf_mw_esm_get_record_count(LfMwEsm *self);

/**
 * lf_mw_esm_get_record:
 * @self: an #LfMwEsm
 * @index: a record index
 *
 * Returns: (transfer full) (nullable): the record, or %NULL
 */
LfMwRecord *
lf_mw_esm_get_record(
	LfMwEsm *self,
	guint    index
);

/**
 * lf_mw_esm_get_type_names:
 * @self: an #LfMwEsm
 *
 * Returns: (transfer full): every record type present, in order of
 *   first appearance
 */
GStrv
lf_mw_esm_get_type_names(LfMwEsm *self);

/**
 * lf_mw_esm_count_type:
 * @self: an #LfMwEsm
 * @type: a four-character record type
 *
 * Returns: the number of records of @type
 */
guint
lf_mw_esm_count_type(
	LfMwEsm     *self,
	const gchar *type
);

/**
 * lf_mw_esm_get_records_of_type:
 * @self: an #LfMwEsm
 * @type: a four-character record type
 *
 * Returns: (transfer container) (element-type LfMwRecord): the records
 *   of @type in file order
 */
GPtrArray *
lf_mw_esm_get_records_of_type(
	LfMwEsm     *self,
	const gchar *type
);

/**
 * lf_mw_esm_find:
 * @self: an #LfMwEsm
 * @type: a four-character record type
 * @id: an editor id, any case
 *
 * When a plugin defines an id twice, the later record wins (as in the
 * game).
 *
 * Returns: (transfer full) (nullable): the record, or %NULL
 */
LfMwRecord *
lf_mw_esm_find(
	LfMwEsm     *self,
	const gchar *type,
	const gchar *id
);

G_END_DECLS

#endif /* LF_MW_ESM_H */
