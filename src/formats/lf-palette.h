/*
 * lf-palette.h - 256-colour Daggerfall palette
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PALETTE_H
#define LF_PALETTE_H

#include <glib-object.h>
#include "lf-types.h"

G_BEGIN_DECLS

#define LF_TYPE_PALETTE (lf_palette_get_type())

/**
 * LfPalette:
 *
 * A 256-entry RGB palette as stored in PAL (768 bytes) and COL
 * (8-byte header + 768 bytes) files.  ART_PAL.COL colours textures;
 * MAP.PAL holds 6-bit values and is scaled by 4 on load.
 *
 * A reference-counted boxed type; palettes are immutable once loaded.
 * Ported from Daggerfall Unity's DFPalette (MIT).
 */
typedef struct _LfPalette LfPalette;

GType
lf_palette_get_type(void) G_GNUC_CONST;

/**
 * lf_palette_new_from_bytes:
 * @bytes: a 768-byte PAL or 776-byte COL image
 * @scale: multiplier applied to every component (1, or 4 for 6-bit palettes)
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the palette, or %NULL with
 *   %LF_ERROR_INVALID_DATA when the size is neither 768 nor 776
 */
LfPalette *
lf_palette_new_from_bytes(
	GBytes  *bytes,
	guint    scale,
	GError **error
);

/**
 * lf_palette_new_from_file:
 * @path: a PAL or COL file
 * @error: return location for a #GError
 *
 * Files named MAP.PAL (any case) are scaled by 4.
 *
 * Returns: (transfer full) (nullable): the palette, or %NULL
 */
LfPalette *
lf_palette_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_palette_new_grayscale:
 *
 * Returns: (transfer full): a palette mapping index i to (i, i, i)
 */
LfPalette *
lf_palette_new_grayscale(void);

/**
 * lf_palette_ref:
 * @self: an #LfPalette
 *
 * Returns: (transfer full): @self
 */
LfPalette *
lf_palette_ref(LfPalette *self);

/**
 * lf_palette_unref:
 * @self: an #LfPalette
 */
void
lf_palette_unref(LfPalette *self);

/**
 * lf_palette_get_color:
 * @self: an #LfPalette
 * @index: colour index 0-255
 * @r: (out): red
 * @g: (out): green
 * @b: (out): blue
 */
void
lf_palette_get_color(
	LfPalette *self,
	guint8     index,
	guint8    *r,
	guint8    *g,
	guint8    *b
);

/**
 * lf_palette_get_data:
 * @self: an #LfPalette
 *
 * Returns: (transfer none) (array fixed-size=768): RGB triplets
 */
const guint8 *
lf_palette_get_data(LfPalette *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfPalette, lf_palette_unref)

G_END_DECLS

#endif /* LF_PALETTE_H */
