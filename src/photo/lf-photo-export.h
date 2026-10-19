/*
 * lf-photo-export.h - photo mode's JPEG and WebP files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps (G10, M21 U21.5; docs/photo/capture.org, "Formats").  libregnum's
 * photo mode writes PNG only: raylib's vendored build has no JPEG
 * encoder and must not be changed.  These functions turn the PNG it wrote
 * into a JPEG (libjpeg, as libjpeg-turbo ships it) or a WebP (libwebp),
 * both optional build dependencies found through pkg-config, and carry
 * the PNG's text entries along: JPEG COM segments "key<TAB>value", and a
 * WebP XMP chunk in librefall's namespace.  lf_photo_export_read_metadata()
 * reads any of the three back.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PHOTO_EXPORT_H
#define LF_PHOTO_EXPORT_H

#include <glib-object.h>

G_BEGIN_DECLS

/**
 * LfPhotoFormat:
 * @LF_PHOTO_FORMAT_PNG: lossless PNG with tEXt chunks (libregnum's own)
 * @LF_PHOTO_FORMAT_JPEG: JPEG at photo.quality with COM segments
 * @LF_PHOTO_FORMAT_WEBP: lossy WebP at photo.quality with an XMP chunk
 *
 * The file a photo is saved as (photo.format).  Nicks: "png", "jpeg",
 * "webp".
 */
typedef enum {
	LF_PHOTO_FORMAT_PNG,
	LF_PHOTO_FORMAT_JPEG,
	LF_PHOTO_FORMAT_WEBP
} LfPhotoFormat;

GType lf_photo_format_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PHOTO_FORMAT (lf_photo_format_get_type())

/**
 * LF_PHOTO_XMP_NAMESPACE:
 *
 * The XMP namespace of librefall's photo entries in a WebP file.
 */
#define LF_PHOTO_XMP_NAMESPACE "https://gitlab.com/zachpodbielniak/librefall/ns/photo/1.0/"

/**
 * lf_photo_format_is_available:
 * @format: a format
 *
 * Returns: whether this build can write @format (PNG always; JPEG with
 *   libjpeg, WebP with libwebp at build time)
 */
gboolean
lf_photo_format_is_available(LfPhotoFormat format);

/**
 * lf_photo_format_get_extension:
 * @format: a format
 *
 * Returns: (transfer none): the file extension without the dot ("png",
 *   "jpg", "webp")
 */
const gchar *
lf_photo_format_get_extension(LfPhotoFormat format);

/**
 * lf_photo_export_convert:
 * @png_path: a PNG photo
 * @format: what to turn it into
 * @quality: 1 .. 100 (clamped)
 * @error: (nullable): a location for an error
 *
 * Writes @png_path's picture and text entries as @format beside it (the
 * same name with the format's extension) and removes the PNG.  With
 * %LF_PHOTO_FORMAT_PNG nothing happens and a copy of @png_path is
 * returned.  On failure the PNG stays and nothing else is left behind.
 *
 * Returns: (transfer full) (nullable): the path written, or %NULL with
 *   @error set (%LF_ERROR_UNSUPPORTED when the format is not built in)
 */
gchar *
lf_photo_export_convert(
	const gchar    *png_path,
	LfPhotoFormat   format,
	gint            quality,
	GError        **error
);

/**
 * lf_photo_export_read_metadata:
 * @path: a photo (PNG, JPEG or WebP, told by its first bytes)
 * @error: (nullable): a location for an error
 *
 * Reads a photo's text entries: a PNG's tEXt chunks, a JPEG's COM
 * segments of the form "key<TAB>value", a WebP's XMP attributes in
 * #LF_PHOTO_XMP_NAMESPACE.
 *
 * Returns: (transfer full) (element-type utf8 utf8) (nullable): key to
 *   value, or %NULL with @error set when the file is missing or not one
 *   of the three
 */
GHashTable *
lf_photo_export_read_metadata(
	const gchar  *path,
	GError      **error
);

G_END_DECLS

#endif /* LF_PHOTO_EXPORT_H */
