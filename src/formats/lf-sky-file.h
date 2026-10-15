/*
 * lf-sky-file.h - Daggerfall SKY??.DAT reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SKY_FILE_H
#define LF_SKY_FILE_H

#include <gio/gio.h>
#include "lf-types.h"
#include "formats/lf-indexed-image.h"
#include "formats/lf-palette.h"

G_BEGIN_DECLS

/**
 * LF_SKY_FRAME_WIDTH:
 *
 * Width of every sky image.
 */
#define LF_SKY_FRAME_WIDTH (512)

/**
 * LF_SKY_FRAME_HEIGHT:
 *
 * Height of every sky image.
 */
#define LF_SKY_FRAME_HEIGHT (220)

/**
 * LF_SKY_FRAME_COUNT:
 *
 * Frames (and palettes) per record: the sky from sunrise to noon.
 */
#define LF_SKY_FRAME_COUNT (32)

/**
 * LF_SKY_RECORD_COUNT:
 *
 * Records per file: 0 is the east half of the sky, 1 the west half.
 */
#define LF_SKY_RECORD_COUNT (2)

/**
 * LF_SKY_FILE_SIZE:
 *
 * Minimum size of a SKY??.DAT file: 32 palette blocks and light tables
 * up to the image data at 549120, then 64 images.
 */
#define LF_SKY_FILE_SIZE (549120 + 64 * 512 * 220)

#define LF_TYPE_SKY_FILE (lf_sky_file_get_type())

G_DECLARE_FINAL_TYPE(LfSkyFile, lf_sky_file, LF, SKY_FILE, GObject)

/**
 * LfSkyFile:
 *
 * One SKY??.DAT file: 32 palettes (one per time-of-day frame) and two
 * 32-frame animations of 512×220 sky images (east and west).  Frame n
 * of either record is drawn with palette n.  Afternoon skies replay
 * the frames backwards with the halves swapped (a renderer concern).
 *
 * Ported from Daggerfall Unity's SkyFile (MIT).
 */

/**
 * lf_sky_file_new_from_bytes:
 * @bytes: the file contents
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the sky file, or %NULL with
 *   %LF_ERROR_INVALID_DATA when the file is shorter than
 *   %LF_SKY_FILE_SIZE
 */
LfSkyFile *
lf_sky_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_sky_file_new_from_file:
 * @path: path to a SKY??.DAT file
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the sky file, or %NULL
 */
LfSkyFile *
lf_sky_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_sky_file_index_to_filename:
 * @index: a sky index (0-99)
 *
 * Returns: (transfer full): the file name, e.g. "SKY07.DAT"
 */
gchar *
lf_sky_file_index_to_filename(guint index);

/**
 * lf_sky_file_get_palette:
 * @self: an #LfSkyFile
 * @frame: a frame index below %LF_SKY_FRAME_COUNT
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the palette of @frame, or %NULL
 *   with %LF_ERROR_NOT_FOUND
 */
LfPalette *
lf_sky_file_get_palette(
	LfSkyFile  *self,
	guint       frame,
	GError    **error
);

/**
 * lf_sky_file_get_frame:
 * @self: an #LfSkyFile
 * @record: 0 (east) or 1 (west)
 * @frame: a frame index below %LF_SKY_FRAME_COUNT
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the 512×220 image, or %NULL
 *   with %LF_ERROR_NOT_FOUND
 */
LfIndexedImage *
lf_sky_file_get_frame(
	LfSkyFile  *self,
	guint       record,
	guint       frame,
	GError    **error
);

G_END_DECLS

#endif /* LF_SKY_FILE_H */
