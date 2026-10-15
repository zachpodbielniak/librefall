/*
 * lf-img-file.h - Daggerfall *.IMG reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_IMG_FILE_H
#define LF_IMG_FILE_H

#include <gio/gio.h>
#include "lf-types.h"
#include "formats/lf-indexed-image.h"
#include "formats/lf-palette.h"

G_BEGIN_DECLS

#define LF_TYPE_IMG_FILE (lf_img_file_get_type())

G_DECLARE_FINAL_TYPE(LfImgFile, lf_img_file, LF, IMG_FILE, GObject)

/**
 * LfImgFile:
 *
 * One *.IMG file: a single 8-bit indexed image, used by the classic UI
 * (title screens, menus, map backgrounds, icons).
 *
 * Most files start with a 12-byte header (offset, size, compression,
 * data length).  Some carry no header at all; their size is implied by
 * the exact file length (a fixed table of 19 lengths).  Six files
 * (CHGN00I0, DIE_00I0, PICK02I0, PICK03I0, PRIS00I0, TITL00I0) store
 * their own 6-bit palette after the pixel data; it is scaled by 4 on
 * load and returned by lf_img_file_get_palette().  Every other file is
 * drawn with the palette named by lf_img_file_get_palette_name().
 *
 * The image is decoded when the file is loaded.
 *
 * Ported from Daggerfall Unity's ImgFile and BaseImageFile (MIT).
 */

/**
 * lf_img_file_new_from_bytes:
 * @bytes: the file contents
 * @filename: the file name, e.g. "TITL00I0.IMG" (selects the palette
 *   rules and rejects the unsupported files)
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the image file, or %NULL with
 *   %LF_ERROR_UNSUPPORTED (a file without image data) or
 *   %LF_ERROR_INVALID_DATA
 */
LfImgFile *
lf_img_file_new_from_bytes(
	GBytes       *bytes,
	const gchar  *filename,
	GError      **error
);

/**
 * lf_img_file_new_from_file:
 * @path: path to a *.IMG file
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the image file, or %NULL
 */
LfImgFile *
lf_img_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_img_file_is_filename_supported:
 * @filename: an IMG file name (any case, a path is allowed)
 *
 * FMAP0I00.IMG, FMAP0I01.IMG and FMAP0I16.IMG hold no usable image.
 *
 * Returns: %FALSE for those three files
 */
gboolean
lf_img_file_is_filename_supported(const gchar *filename);

/**
 * lf_img_file_filename_has_palette:
 * @filename: an IMG file name (any case, a path is allowed)
 *
 * Returns: %TRUE when the file embeds its own palette
 */
gboolean
lf_img_file_filename_has_palette(const gchar *filename);

/**
 * lf_img_file_palette_name_for:
 * @filename: an IMG file name (any case, a path is allowed)
 *
 * The palette file an IMG is drawn with: FMAP* use FMAP_PAL.COL,
 * NITE* use NIGHTSKY.COL, DANK02I0.IMG uses DANKBMAP.COL,
 * TMAP00I0.IMG uses MAP.PAL and everything else ART_PAL.COL.
 *
 * Returns: (transfer none) (nullable): the palette file name, or
 *   %NULL for files that embed their own palette
 */
const gchar *
lf_img_file_palette_name_for(const gchar *filename);

/**
 * lf_img_file_get_filename:
 * @self: an #LfImgFile
 *
 * Returns: (transfer none): the file's base name
 */
const gchar *
lf_img_file_get_filename(LfImgFile *self);

/**
 * lf_img_file_get_palette_name:
 * @self: an #LfImgFile
 *
 * Returns: (transfer none) (nullable): the palette file to draw with,
 *   or %NULL when the file is palettized
 */
const gchar *
lf_img_file_get_palette_name(LfImgFile *self);

/**
 * lf_img_file_is_headerless:
 * @self: an #LfImgFile
 *
 * Returns: %TRUE when the size came from the file length
 */
gboolean
lf_img_file_is_headerless(LfImgFile *self);

/**
 * lf_img_file_is_palettized:
 * @self: an #LfImgFile
 *
 * Returns: %TRUE when the file carries its own palette
 */
gboolean
lf_img_file_is_palettized(LfImgFile *self);

/**
 * lf_img_file_get_compression:
 * @self: an #LfImgFile
 *
 * Returns: the header's compression code (0 uncompressed, 2 RLE)
 */
guint
lf_img_file_get_compression(LfImgFile *self);

/**
 * lf_img_file_get_width:
 * @self: an #LfImgFile
 *
 * Returns: width in pixels
 */
guint
lf_img_file_get_width(LfImgFile *self);

/**
 * lf_img_file_get_height:
 * @self: an #LfImgFile
 *
 * Returns: height in pixels
 */
guint
lf_img_file_get_height(LfImgFile *self);

/**
 * lf_img_file_get_offset:
 * @self: an #LfImgFile
 * @x: (out) (optional): horizontal draw offset
 * @y: (out) (optional): vertical draw offset
 *
 * Headerless files report (0, 0).
 */
void
lf_img_file_get_offset(
	LfImgFile *self,
	gint      *x,
	gint      *y
);

/**
 * lf_img_file_get_image:
 * @self: an #LfImgFile
 *
 * Returns: (transfer full): the decoded image
 */
LfIndexedImage *
lf_img_file_get_image(LfImgFile *self);

/**
 * lf_img_file_get_palette:
 * @self: an #LfImgFile
 *
 * Returns: (transfer none) (nullable): the embedded palette (already
 *   scaled by 4), or %NULL when the file has none
 */
LfPalette *
lf_img_file_get_palette(LfImgFile *self);

G_END_DECLS

#endif /* LF_IMG_FILE_H */
