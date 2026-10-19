/*
 * lf-mw-pixels-private.h - textures embedded in NIF files (NiPixelData)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps unit G8 (U9.4).  A NiSourceTexture that is not external points at a
 * NiPixelData block holding the pixels in the file.  The decoder turns the
 * first mip level into an RGBA image; the embedded registry hands such an
 * image a name ("nif-embedded/N") that lf_mw_texture_load_image() resolves,
 * so every consumer that loads a mesh's texture by name sees embedded
 * textures like loose ones.  Not installed and not introspected.
 */

#ifndef LF_MW_PIXELS_PRIVATE_H
#define LF_MW_PIXELS_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* what a NiPixelData block holds (the first mip level) */
typedef struct {
	guint32  format;       /* 0 RGB, 1 RGBA, 2 palette, 3 palette with alpha, 4 .. 6 DXT1, DXT3, DXT5 */
	guint32  width;
	guint32  height;
	guint32  bpp;
	guint32  masks[4];     /* red, green, blue, alpha */
	GBytes  *data;         /* the first mip's bytes */
	GBytes  *palette;      /* NiPalette RGBA entries, nullable */
} LfMwPixelData;

/*
 * lf_mw_pixels_decode:
 * @pixels: a NiPixelData block's content
 * @error: return location for a #GError
 *
 * Formats: 0 RGB and 1 RGBA by the block's channel masks (16, 24 or 32
 * bits a pixel; masks of 0 mean byte order R, G, B, A), 2 and 3 palettised
 * (8-bit indices, the palette's RGBA entries), 4, 5 and 6 DXT1, DXT3 and
 * DXT5 through libregnum's DDS decoder.
 *
 * Returns: (transfer full) (nullable): an RGBA8 image, or %NULL with
 *   %LF_ERROR_INVALID_DATA or %LF_ERROR_UNSUPPORTED
 */
GrlImage *
lf_mw_pixels_decode(
	const LfMwPixelData *pixels,
	GError             **error
);

/* registers @image and returns its name ("nif-embedded/N"), g_free() it */
gchar *
lf_mw_embedded_register(GrlImage *image);

/* the registered image of @name, or NULL (transfer none) */
GrlImage *
lf_mw_embedded_lookup(const gchar *name);

G_END_DECLS

#endif /* LF_MW_PIXELS_PRIVATE_H */
