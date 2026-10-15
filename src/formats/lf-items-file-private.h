/*
 * lf-items-file-private.h - LfItemsFile internals for tests and tools
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  lf_items_file_new_from_bytes()
 * reads the version table from the built-in tables
 * (data/tables/fall-exe-versions.yaml through LfTables); this entry point
 * takes the table as an argument so tests can exercise the table path
 * hermetically with rows they build themselves.
 */

#ifndef LF_ITEMS_FILE_PRIVATE_H
#define LF_ITEMS_FILE_PRIVATE_H

#include <glib.h>

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_items_file_new_from_bytes_with_versions:
 * @bytes: the whole FALL.EXE
 * @versions: (nullable): the `versions` node of the version table: a
 *   sequence (`av` or `aa{sv}`) of mappings with the keys "name" (s),
 *   "size", "offset" (any integer type) and "sha256" (s, hex, any case).
 *   Rows lacking a key are ignored.  %NULL skips step 1 (table lookup).
 * @error: return location for a #GError
 *
 * The detection of lf_items_file_new_from_bytes() with an explicit
 * table.  Returns (transfer full) the templates or NULL with
 * LF_ERROR_UNKNOWN_VERSION / LF_ERROR_INVALID_DATA.
 */
LfItemsFile *
lf_items_file_new_from_bytes_with_versions(
	GBytes    *bytes,
	GVariant  *versions,
	GError   **error
);

/*
 * lf_items_file_validate_table:
 * @data: the whole file
 * @size: bytes in @data
 * @offset: candidate offset of the first record
 * @require_signature: also require the first record to be the "Ruby"
 *   signature record (the scan's condition)
 * @error: (nullable): receives LF_ERROR_INVALID_DATA naming the first
 *   record and field that failed
 *
 * The structural validation every accepted table passes (see
 * docs/formats/items.org).  Returns TRUE when all
 * LF_ITEMS_FILE_ITEM_COUNT records validate.
 */
gboolean
lf_items_file_validate_table(
	const guint8  *data,
	gsize          size,
	gint64         offset,
	gboolean       require_signature,
	GError       **error
);

G_END_DECLS

#endif /* LF_ITEMS_FILE_PRIVATE_H */
