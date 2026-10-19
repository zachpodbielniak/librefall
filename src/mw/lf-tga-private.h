/*
 * lf-tga-private.h - Truevision TGA files, decoded without graylib's loader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps unit G8 (U9.4).  Morrowind's textures that were not replaced by DDS
 * are TGA files; graylib's decoder (stb_image) refuses some of them
 * (colour-mapped, run-length coded, 16-bit and bottom-up variants vary by
 * build).  This reader is written from the Truevision TGA file format
 * specification, version 2.0: image types 1 (colour-mapped), 2 (true
 * colour), 3 (greyscale) and their run-length coded forms 9, 10 and 11,
 * pixel depths 8 (grey or index), 15, 16, 24 and 32, either origin.  Not
 * installed and not introspected.
 */

#ifndef LF_TGA_PRIVATE_H
#define LF_TGA_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_tga_decode:
 * @data: a TGA file's bytes
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): an RGBA8 image, top row first, or
 *   %NULL with %LF_ERROR_INVALID_DATA (truncated, an unknown type or depth,
 *   an index past the colour map)
 */
GrlImage *
lf_tga_decode(
	GBytes  *data,
	GError **error
);

G_END_DECLS

#endif /* LF_TGA_PRIVATE_H */
