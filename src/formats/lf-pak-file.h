/*
 * lf-pak-file.h - CLIMATE.PAK / POLITIC.PAK world map reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PAK_FILE_H
#define LF_PAK_FILE_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_PAK_WIDTH:
 *
 * Bytes per unpacked PAK row.  One more than the 1000 map pixel
 * columns; #LfMapsFile adds 1 to X when sampling to line the data up
 * with the height map.
 */
#define LF_PAK_WIDTH (1001)

/**
 * LF_PAK_HEIGHT:
 *
 * Number of PAK rows (one per map pixel row).
 */
#define LF_PAK_HEIGHT (500)

#define LF_TYPE_PAK_FILE (lf_pak_file_get_type())

G_DECLARE_FINAL_TYPE(LfPakFile, lf_pak_file, LF, PAK_FILE, GObject)

/**
 * LfPakFile:
 *
 * An unpacked CLIMATE.PAK or POLITIC.PAK: a 1001 x 500 byte grid over
 * the world map.  CLIMATE.PAK holds #LfClimate values (223-232);
 * POLITIC.PAK holds region index + 128 on land and 64 on water.
 *
 * Layout: 500 little-endian 32-bit row offsets, then run-length rows of
 * (16-bit count, 8-bit value) runs that expand to 1001 bytes each.
 *
 * The unpacked grid is owned and writable so mods and the terrain layer
 * can adjust it, as Daggerfall Unity's PakFile.SetValue allows.
 * Ported from Daggerfall Unity's PakFile (MIT).
 */

/**
 * lf_pak_file_new_from_bytes:
 * @bytes: the whole PAK file
 * @name: (nullable): a name for error messages, e.g. "CLIMATE.PAK"
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the unpacked grid, or %NULL with
 *   %LF_ERROR_INVALID_DATA when the offset table or a row is truncated
 */
LfPakFile *
lf_pak_file_new_from_bytes(
	GBytes       *bytes,
	const gchar  *name,
	GError      **error
);

/**
 * lf_pak_file_new_from_file:
 * @path: path to CLIMATE.PAK or POLITIC.PAK
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the unpacked grid, or %NULL
 */
LfPakFile *
lf_pak_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_pak_file_get_value:
 * @self: an #LfPakFile
 * @x: column, 0 to %LF_PAK_WIDTH - 1
 * @y: row, 0 to %LF_PAK_HEIGHT - 1
 *
 * Returns: the byte at (@x, @y), or -1 when out of range
 */
gint
lf_pak_file_get_value(
	LfPakFile *self,
	gint       x,
	gint       y
);

/**
 * lf_pak_file_set_value:
 * @self: an #LfPakFile
 * @x: column, 0 to %LF_PAK_WIDTH - 1
 * @y: row, 0 to %LF_PAK_HEIGHT - 1
 * @value: the new byte
 *
 * Returns: %TRUE when (@x, @y) is in range and was written
 */
gboolean
lf_pak_file_set_value(
	LfPakFile *self,
	gint       x,
	gint       y,
	guint8     value
);

/**
 * lf_pak_file_get_data:
 * @self: an #LfPakFile
 * @n_bytes: (out): %LF_PAK_WIDTH * %LF_PAK_HEIGHT
 *
 * Returns: (transfer none) (array length=n_bytes): the unpacked grid,
 *   row-major
 */
const guint8 *
lf_pak_file_get_data(
	LfPakFile *self,
	gsize     *n_bytes
);

G_END_DECLS

#endif /* LF_PAK_FILE_H */
