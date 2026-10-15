/*
 * lf-texture-file.h - Daggerfall TEXTURE.nnn reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TEXTURE_FILE_H
#define LF_TEXTURE_FILE_H

#include <gio/gio.h>
#include "lf-types.h"
#include "formats/lf-indexed-image.h"

G_BEGIN_DECLS

/**
 * LF_TEXTURE_SOLID_SIZE:
 *
 * Edge length of the generated images of the solid-colour archives
 * TEXTURE.000 and TEXTURE.001.
 */
#define LF_TEXTURE_SOLID_SIZE (32)

#define LF_TYPE_TEXTURE_FILE (lf_texture_file_get_type())

G_DECLARE_FINAL_TYPE(LfTextureFile, lf_texture_file, LF, TEXTURE_FILE, GObject)

/**
 * LfTextureFile:
 *
 * One TEXTURE.nnn archive: a set of records (textures or billboard
 * animations), each with one or more frames.  Wall/ground textures use
 * the archive palette ART_PAL.COL.
 *
 * TEXTURE.000 and TEXTURE.001 hold no pixel data: their records are
 * solid colours (palette index = record, or 128 + record) and decode to
 * 32×32 images.  Frames are decoded on request.
 *
 * Ported from Daggerfall Unity's TextureFile (MIT).
 */

/**
 * lf_texture_file_new_from_bytes:
 * @bytes: the archive
 * @filename: the archive's file name, e.g. "TEXTURE.210" (selects the
 *   solid-colour variants)
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the archive, or %NULL
 */
LfTextureFile *
lf_texture_file_new_from_bytes(
	GBytes       *bytes,
	const gchar  *filename,
	GError      **error
);

/**
 * lf_texture_file_new_from_file:
 * @path: path to a TEXTURE.nnn file
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the archive, or %NULL
 */
LfTextureFile *
lf_texture_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_texture_file_archive_from_name:
 * @filename: a name such as "TEXTURE.210" (any case)
 *
 * Returns: the archive number, or -1 when @filename is not TEXTURE.nnn
 */
gint
lf_texture_file_archive_from_name(const gchar *filename);

/**
 * lf_texture_file_is_spectral_archive:
 * @archive: an archive number
 *
 * Ghost (273), wraith (278) and Lysandus (473) are drawn translucent.
 *
 * Returns: %TRUE for spectral archives
 */
gboolean
lf_texture_file_is_spectral_archive(gint archive);

/**
 * lf_texture_file_get_description:
 * @self: an #LfTextureFile
 *
 * Returns: (transfer none): the archive's descriptive name
 */
const gchar *
lf_texture_file_get_description(LfTextureFile *self);

/**
 * lf_texture_file_get_record_count:
 * @self: an #LfTextureFile
 *
 * Returns: the number of records
 */
guint
lf_texture_file_get_record_count(LfTextureFile *self);

/**
 * lf_texture_file_get_frame_count:
 * @self: an #LfTextureFile
 * @record: a record index
 *
 * Returns: frames in @record (1 for solid colours), 0 when out of range
 */
guint
lf_texture_file_get_frame_count(
	LfTextureFile *self,
	guint          record
);

/**
 * lf_texture_file_get_size:
 * @self: an #LfTextureFile
 * @record: a record index
 * @width: (out) (optional): width in pixels
 * @height: (out) (optional): height in pixels
 *
 * Returns: %TRUE when @record exists
 */
gboolean
lf_texture_file_get_size(
	LfTextureFile *self,
	guint          record,
	guint         *width,
	guint         *height
);

/**
 * lf_texture_file_get_offset:
 * @self: an #LfTextureFile
 * @record: a record index
 * @x: (out) (optional): horizontal draw offset
 * @y: (out) (optional): vertical draw offset
 *
 * Returns: %TRUE when @record exists
 */
gboolean
lf_texture_file_get_offset(
	LfTextureFile *self,
	guint          record,
	gint          *x,
	gint          *y
);

/**
 * lf_texture_file_get_scale:
 * @self: an #LfTextureFile
 * @record: a record index
 * @x: (out) (optional): horizontal billboard scale (signed, 1/256ths)
 * @y: (out) (optional): vertical billboard scale (signed, 1/256ths)
 *
 * Returns: %TRUE when @record exists
 */
gboolean
lf_texture_file_get_scale(
	LfTextureFile *self,
	guint          record,
	gint          *x,
	gint          *y
);

/**
 * lf_texture_file_get_frame:
 * @self: an #LfTextureFile
 * @record: a record index
 * @frame: a frame index
 * @error: return location for a #GError
 *
 * Decodes one frame.
 *
 * Returns: (transfer full) (nullable): the image, or %NULL with
 *   %LF_ERROR_NOT_FOUND (bad indices) or %LF_ERROR_INVALID_DATA
 */
LfIndexedImage *
lf_texture_file_get_frame(
	LfTextureFile  *self,
	guint           record,
	guint           frame,
	GError        **error
);

G_END_DECLS

#endif /* LF_TEXTURE_FILE_H */
