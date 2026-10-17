/*
 * lf-mw-bsa.h - Morrowind (TES3) BSA archives
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MW_BSA_H
#define LF_MW_BSA_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_MW_BSA_VERSION:
 *
 * The version word every TES3 archive starts with.
 */
#define LF_MW_BSA_VERSION (0x00000100u)

#define LF_TYPE_MW_BSA (lf_mw_bsa_get_type())

G_DECLARE_FINAL_TYPE(LfMwBsa, lf_mw_bsa, LF, MW_BSA, GObject)

/**
 * LfMwBsa:
 *
 * A read-only TES3 (Morrowind) BSA archive, read from the public
 * description of the format: a 12-byte header (version 0x100, the
 * offset of the hash table past the header, the file count), per file a
 * size and an offset into the data section, per file an offset into
 * the name block, the NUL-terminated names, per file a 64-bit name
 * hash, then the file data.
 *
 * Names are stored lower case with backslashes; this API hands them out
 * with forward slashes ("meshes/r/xguar.nif") and every lookup accepts
 * either separator in any case.  File data is returned as #GBytes
 * slices of the archive, without copying.
 */

/**
 * lf_mw_bsa_new_from_bytes:
 * @bytes: the whole archive
 * @name: (nullable): a name for error messages, e.g. "Morrowind.bsa"
 * @error: return location for a #GError
 *
 * Validates the header and every directory entry: counts that do not
 * fit the file, names that run off their block and data past the end
 * are %LF_ERROR_INVALID_DATA.
 *
 * Returns: (transfer full) (nullable): the archive, or %NULL
 */
LfMwBsa *
lf_mw_bsa_new_from_bytes(
	GBytes       *bytes,
	const gchar  *name,
	GError      **error
);

/**
 * lf_mw_bsa_new_from_file:
 * @path: a .bsa file
 * @error: return location for a #GError
 *
 * Maps @path read-only and parses it.
 *
 * Returns: (transfer full) (nullable): the archive, or %NULL
 */
LfMwBsa *
lf_mw_bsa_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_mw_bsa_get_count:
 * @self: an #LfMwBsa
 *
 * Returns: the number of files
 */
guint
lf_mw_bsa_get_count(LfMwBsa *self);

/**
 * lf_mw_bsa_get_name:
 * @self: an #LfMwBsa
 * @index: a file index
 *
 * Returns: (transfer none) (nullable): the file's path with forward
 *   slashes, or %NULL when @index is out of range
 */
const gchar *
lf_mw_bsa_get_name(
	LfMwBsa *self,
	guint    index
);

/**
 * lf_mw_bsa_get_size:
 * @self: an #LfMwBsa
 * @index: a file index
 *
 * Returns: the file's size in bytes (0 when out of range)
 */
guint32
lf_mw_bsa_get_size(
	LfMwBsa *self,
	guint    index
);

/**
 * lf_mw_bsa_get_hash:
 * @self: an #LfMwBsa
 * @index: a file index
 * @out_low: (out) (optional): the first 32-bit word of the stored hash
 * @out_high: (out) (optional): the second 32-bit word
 *
 * Returns: %TRUE when @index exists
 */
gboolean
lf_mw_bsa_get_hash(
	LfMwBsa *self,
	guint    index,
	guint32 *out_low,
	guint32 *out_high
);

/**
 * lf_mw_bsa_find:
 * @self: an #LfMwBsa
 * @name: a path inside the archive, any case, '/' or '\'
 *
 * Returns: the file index, or -1
 */
gint
lf_mw_bsa_find(
	LfMwBsa     *self,
	const gchar *name
);

/**
 * lf_mw_bsa_get_data:
 * @self: an #LfMwBsa
 * @index: a file index
 *
 * Returns: (transfer full) (nullable): the file's bytes, or %NULL when
 *   @index is out of range
 */
GBytes *
lf_mw_bsa_get_data(
	LfMwBsa *self,
	guint    index
);

/**
 * lf_mw_bsa_extract:
 * @self: an #LfMwBsa
 * @name: a path inside the archive
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the file's bytes, or %NULL with
 *   %LF_ERROR_NOT_FOUND
 */
GBytes *
lf_mw_bsa_extract(
	LfMwBsa      *self,
	const gchar  *name,
	GError      **error
);

/**
 * lf_mw_bsa_hash_name:
 * @name: a path, any case, '/' or '\'
 * @out_low: (out): the first hash word
 * @out_high: (out): the second hash word
 *
 * Computes the TES3 archive hash of @name after normalising it (lower
 * case, backslashes): the first word XORs the bytes of the first half
 * shifted by 0, 8, 16, 24 ..., the second XORs the bytes of the second
 * half the same way and rotates right by the low five bits of each
 * shifted byte.
 */
void
lf_mw_bsa_hash_name(
	const gchar *name,
	guint32     *out_low,
	guint32     *out_high
);

/**
 * lf_mw_bsa_normalize_name:
 * @name: a path
 *
 * Returns: (transfer full): @name in lower case with forward slashes,
 *   leading slashes removed
 */
gchar *
lf_mw_bsa_normalize_name(const gchar *name);

G_END_DECLS

#endif /* LF_MW_BSA_H */
