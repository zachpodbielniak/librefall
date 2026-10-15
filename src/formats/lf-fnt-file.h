/*
 * lf-fnt-file.h - Daggerfall FONT000?.FNT reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FNT_FILE_H
#define LF_FNT_FILE_H

#include <gio/gio.h>
#include "lf-types.h"
#include "formats/lf-indexed-image.h"

G_BEGIN_DECLS

/**
 * LF_FNT_GLYPH_COUNT:
 *
 * Glyphs in every FNT file.  Glyph 0 is ASCII 33 ('!') in the classic
 * text renderer.
 */
#define LF_FNT_GLYPH_COUNT (240)

/**
 * LF_FNT_GLYPH_DATA_LENGTH:
 *
 * Bytes of bitmap data per glyph: 16 rows of 16 bits.
 */
#define LF_FNT_GLYPH_DATA_LENGTH (32)

/**
 * LF_FNT_GLYPH_DIMENSION:
 *
 * Glyph bitmaps are LF_FNT_GLYPH_DIMENSION pixels square.
 */
#define LF_FNT_GLYPH_DIMENSION (16)

#define LF_TYPE_FNT_FILE (lf_fnt_file_get_type())

G_DECLARE_FINAL_TYPE(LfFntFile, lf_fnt_file, LF, FNT_FILE, GObject)

/**
 * LfFntFile:
 *
 * One FONT000?.FNT bitmap font: a fixed cell size, then 240 glyphs,
 * each with a pixel width and a 16×16 one-bit bitmap.
 *
 * Ported from Daggerfall Unity's FntFile (MIT).
 */

/**
 * lf_fnt_file_new_from_bytes:
 * @bytes: the file contents
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the font, or %NULL with
 *   %LF_ERROR_INVALID_DATA when the glyph table or a glyph's data lies
 *   outside the file
 */
LfFntFile *
lf_fnt_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_fnt_file_new_from_file:
 * @path: path to a FONT000?.FNT file
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the font, or %NULL
 */
LfFntFile *
lf_fnt_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_fnt_file_get_fixed_width:
 * @self: an #LfFntFile
 *
 * Returns: the header's fixed glyph width
 */
guint
lf_fnt_file_get_fixed_width(LfFntFile *self);

/**
 * lf_fnt_file_get_fixed_height:
 * @self: an #LfFntFile
 *
 * Returns: the header's fixed glyph height (the line height)
 */
guint
lf_fnt_file_get_fixed_height(LfFntFile *self);

/**
 * lf_fnt_file_get_glyph_width:
 * @self: an #LfFntFile
 * @index: a glyph index below %LF_FNT_GLYPH_COUNT
 *
 * Returns: the glyph's pixel width, or -1 when out of range
 */
gint
lf_fnt_file_get_glyph_width(
	LfFntFile *self,
	guint      index
);

/**
 * lf_fnt_file_get_glyph_data:
 * @self: an #LfFntFile
 * @index: a glyph index below %LF_FNT_GLYPH_COUNT
 *
 * Returns: (transfer full) (nullable): the 32 raw bitmap bytes, or
 *   %NULL when out of range
 */
GBytes *
lf_fnt_file_get_glyph_data(
	LfFntFile *self,
	guint      index
);

/**
 * lf_fnt_file_get_glyph_row:
 * @self: an #LfFntFile
 * @index: a glyph index below %LF_FNT_GLYPH_COUNT
 * @row: a row, 0 (top) to 15
 *
 * One bitmap row as a 16-bit mask: bit 15 is the leftmost pixel.  The
 * file stores each row little-endian, so the left eight pixels are the
 * row's second byte.
 *
 * Returns: the row mask, 0 when out of range
 */
guint16
lf_fnt_file_get_glyph_row(
	LfFntFile *self,
	guint      index,
	guint      row
);

/**
 * lf_fnt_file_get_glyph_image:
 * @self: an #LfFntFile
 * @index: a glyph index below %LF_FNT_GLYPH_COUNT
 * @color_index: palette index for set pixels (DFU uses 127)
 * @error: return location for a #GError
 *
 * Expands a glyph into a 16×16 image: @color_index where a bit is set,
 * 0 elsewhere.  Only the left lf_fnt_file_get_glyph_width() columns are
 * meant to be drawn.
 *
 * Returns: (transfer full) (nullable): the image, or %NULL with
 *   %LF_ERROR_NOT_FOUND
 */
LfIndexedImage *
lf_fnt_file_get_glyph_image(
	LfFntFile  *self,
	guint       index,
	guint8      color_index,
	GError    **error
);

G_END_DECLS

#endif /* LF_FNT_FILE_H */
