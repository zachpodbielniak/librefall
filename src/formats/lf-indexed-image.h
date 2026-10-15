/*
 * lf-indexed-image.h - palette-indexed 8-bit image
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_INDEXED_IMAGE_H
#define LF_INDEXED_IMAGE_H

#include <glib-object.h>
#include "lf-types.h"
#include "formats/lf-palette.h"

G_BEGIN_DECLS

/**
 * LF_TRANSPARENT_INDEX:
 *
 * Palette index Daggerfall treats as transparent in billboards and
 * cutout textures.
 */
#define LF_TRANSPARENT_INDEX (0)

#define LF_TYPE_INDEXED_IMAGE (lf_indexed_image_get_type())

/**
 * LfIndexedImage:
 *
 * An 8-bit palette-indexed image, top row first: what every Daggerfall
 * image format decodes to.  Convert with lf_indexed_image_to_rgba()
 * once the palette is known.  Reference-counted, immutable.
 */
typedef struct _LfIndexedImage LfIndexedImage;

GType
lf_indexed_image_get_type(void) G_GNUC_CONST;

/**
 * lf_indexed_image_new:
 * @width: width in pixels (> 0)
 * @height: height in pixels (> 0)
 * @pixels: exactly @width × @height indices
 *
 * Returns: (transfer full) (nullable): the image, or %NULL when the
 *   size of @pixels does not match
 */
LfIndexedImage *
lf_indexed_image_new(
	guint   width,
	guint   height,
	GBytes *pixels
);

/**
 * lf_indexed_image_ref:
 * @self: an #LfIndexedImage
 *
 * Returns: (transfer full): @self
 */
LfIndexedImage *
lf_indexed_image_ref(LfIndexedImage *self);

/**
 * lf_indexed_image_unref:
 * @self: an #LfIndexedImage
 */
void
lf_indexed_image_unref(LfIndexedImage *self);

/**
 * lf_indexed_image_get_width:
 * @self: an #LfIndexedImage
 *
 * Returns: width in pixels
 */
guint
lf_indexed_image_get_width(LfIndexedImage *self);

/**
 * lf_indexed_image_get_height:
 * @self: an #LfIndexedImage
 *
 * Returns: height in pixels
 */
guint
lf_indexed_image_get_height(LfIndexedImage *self);

/**
 * lf_indexed_image_get_pixels:
 * @self: an #LfIndexedImage
 *
 * Returns: (transfer none): the indices, row-major, top row first
 */
GBytes *
lf_indexed_image_get_pixels(LfIndexedImage *self);

/**
 * lf_indexed_image_to_rgba:
 * @self: an #LfIndexedImage
 * @palette: the palette to apply
 * @transparent_index: index rendered fully transparent, or -1 for none
 *
 * Returns: (transfer full): width × height × 4 bytes of RGBA8
 */
GBytes *
lf_indexed_image_to_rgba(
	LfIndexedImage *self,
	LfPalette      *palette,
	gint            transparent_index
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfIndexedImage, lf_indexed_image_unref)

G_END_DECLS

#endif /* LF_INDEXED_IMAGE_H */
