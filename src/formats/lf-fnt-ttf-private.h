/*
 * lf-fnt-ttf-private.h - an outline font rasterised into a classic FNT (gaps G8)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity replaces a classic font's smooth (SDF) variant with
 * `Fonts/FONTnnnn-SDF.ttf` or `.otf` (DaggerfallFont.ReplaceTMPFontFromFile(),
 * MIT, Daggerfall Workshop).  librefall draws the classic bitmap fonts, so
 * the outline font is rasterised once, on the CPU, by raylib's font code
 * (stb_truetype: LoadFontData(), no graphics context), into the FNT layout
 * the UI already draws: glyph cells of 16 x 16 one-bit pixels at the
 * original font's line height.  Not installed and not introspected.
 */

#ifndef LF_FNT_TTF_PRIVATE_H
#define LF_FNT_TTF_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_fnt_bytes_from_ttf:
 * The FNT file bytes of the TrueType or OpenType font @ttf rasterised at
 * @height pixels (the original FNT's line height, 1 .. 16): glyph i is the
 * codepoint 33 + i (ASCII, then Latin-1 and on), placed in its 16 x 16
 * cell at the font's own offsets from the line's top, a pixel set where the
 * coverage is half or more, its width the glyph's advance (1 .. 16); a
 * codepoint the font lacks is an empty glyph of @fixed_width.  The header
 * keeps @fixed_width and @height.  NULL with LF_ERROR_INVALID_DATA when
 * the font does not load or has no glyph at all.
 */
GBytes *
lf_fnt_bytes_from_ttf(
	GBytes  *ttf,
	guint    height,
	guint    fixed_width,
	GError **error
);

G_END_DECLS

#endif /* LF_FNT_TTF_PRIVATE_H */
