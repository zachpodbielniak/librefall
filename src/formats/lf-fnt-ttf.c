/*
 * lf-fnt-ttf.c - an outline font rasterised into a classic FNT (gaps G8)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-fnt-ttf-private.h.  raylib's LoadFontData() runs stb_truetype on
 * the CPU and hands back one grayscale image per codepoint with its
 * offsets and advance at the requested size; nothing is uploaded, so this
 * works headless and off the render thread.
 */

#include "librefall.h"
#include "formats/lf-fnt-ttf-private.h"

#include <raylib.h>
#include <string.h>

#define CELL (LF_FNT_GLYPH_DIMENSION)

static void
put_u16(
	guint8  *p,
	guint16  v
){
	p[0] = (guint8)(v & 0xff);
	p[1] = (guint8)(v >> 8);
}

static guint32
be32(const guint8 *p)
{
	return ((guint32)p[0] << 24) | ((guint32)p[1] << 16) | ((guint32)p[2] << 8) | (guint32)p[3];
}

/*
 * sfnt_plausible:
 * stb_truetype trusts the file's offsets, so the table directory is
 * checked first: an sfnt version stb reads (TrueType 1.0, "true" or
 * "OTTO"), every table inside the file, and the tables it needs present
 * (cmap, head, hhea, hmtx, and glyf with loca or CFF).  This keeps a
 * truncated or unrelated file away from it; a crafted font whose tables'
 * insides lie can still mislead it, so outline fonts are read only from
 * the player's own packs and mods.
 */
static gboolean
sfnt_plausible(
	const guint8 *data,
	gsize         size
){
	static const gchar *const needed[] = { "cmap", "head", "hhea", "hmtx" };
	guint32 version;
	guint tables;
	guint found;
	gboolean glyf;
	gboolean loca;
	gboolean cff;
	guint i;
	guint k;

	if (size < 12)
		return FALSE;
	version = be32(data);
	if (version != 0x00010000u && version != 0x74727565u && version != 0x4f54544fu)
		return FALSE;
	tables = ((guint)data[4] << 8) | data[5];
	if (tables == 0 || tables > 256 || 12 + (gsize)tables * 16 > size)
		return FALSE;
	found = 0;
	glyf = loca = cff = FALSE;
	for (i = 0; i < tables; i++) {
		const guint8 *entry = data + 12 + (gsize)i * 16;
		guint64 offset = be32(entry + 8);
		guint64 length = be32(entry + 12);

		if (offset + length > size)
			return FALSE;
		for (k = 0; k < G_N_ELEMENTS(needed); k++)
			if (memcmp(entry, needed[k], 4) == 0)
				found |= 1u << k;
		glyf = glyf || memcmp(entry, "glyf", 4) == 0;
		loca = loca || memcmp(entry, "loca", 4) == 0;
		cff = cff || memcmp(entry, "CFF ", 4) == 0;
	}
	return found == (1u << G_N_ELEMENTS(needed)) - 1u && ((glyf && loca) || cff);
}

GBytes *
lf_fnt_bytes_from_ttf(
	GBytes  *ttf,
	guint    height,
	guint    fixed_width,
	GError **error
){
	g_autofree gint *codepoints = NULL;
	g_autofree guint8 *out = NULL;
	GlyphInfo *glyphs;
	const guint8 *data;
	gsize size;
	gsize total;
	gsize header;
	gint count;
	guint drawn;
	guint i;

	g_return_val_if_fail(ttf != NULL, NULL);

	data = (const guint8 *)g_bytes_get_data(ttf, &size);
	height = CLAMP(height, 1u, (guint)CELL);
	fixed_width = CLAMP(fixed_width, 1u, (guint)CELL);
	if (data == NULL || size < 12 || size > G_MAXINT || !sfnt_plausible(data, size)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not an outline font (%" G_GSIZE_FORMAT
		            " bytes)", size);
		return NULL;
	}

	/* every glyph of the FNT: codepoints 33 .. 272 */
	codepoints = g_new(gint, LF_FNT_GLYPH_COUNT);
	for (i = 0; i < LF_FNT_GLYPH_COUNT; i++)
		codepoints[i] = 33 + (gint)i;
	count = 0;
	glyphs = LoadFontData(data, (gint)size, (gint)height, codepoints, LF_FNT_GLYPH_COUNT,
	                      FONT_DEFAULT, &count);
	if (glyphs == NULL || count <= 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    "the outline font does not load (stb_truetype)");
		return NULL;
	}

	/* the header, then the 240 cells */
	header = 4 + (gsize)LF_FNT_GLYPH_COUNT * 4;
	total = header + (gsize)LF_FNT_GLYPH_COUNT * LF_FNT_GLYPH_DATA_LENGTH;
	out = g_new0(guint8, total);
	put_u16(out, (guint16)fixed_width);
	put_u16(out + 2, (guint16)height);
	drawn = 0;
	for (i = 0; i < LF_FNT_GLYPH_COUNT; i++) {
		guint8 *cell;
		guint width;
		gint k;

		cell = out + header + (gsize)i * LF_FNT_GLYPH_DATA_LENGTH;
		put_u16(out + 4 + i * 4, (guint16)(header + (gsize)i * LF_FNT_GLYPH_DATA_LENGTH));
		width = fixed_width;
		for (k = 0; k < count; k++) {
			const GlyphInfo *g = &glyphs[k];
			const guint8 *px;
			guint16 rows[CELL];
			gint x;
			gint y;
			gboolean any;

			if (g->value != codepoints[i])
				continue;
			/* stb_truetype answers a missing codepoint with glyph 0
			 * (.notdef): an empty image then */
			if (g->advanceX > 0)
				width = (guint)CLAMP(g->advanceX, 1, CELL);
			memset(rows, 0, sizeof(rows));
			any = FALSE;
			px = (const guint8 *)g->image.data;
			if (px != NULL && g->image.format == PIXELFORMAT_UNCOMPRESSED_GRAYSCALE) {
				for (y = 0; y < g->image.height; y++) {
					gint row = g->offsetY + y;

					if (row < 0 || row >= CELL)
						continue;
					for (x = 0; x < g->image.width; x++) {
						gint column = g->offsetX + x;

						if (column < 0 || column >= CELL ||
						    px[(gsize)y * (gsize)g->image.width + (gsize)x] < 128)
							continue;
						rows[row] |= (guint16)(0x8000u >> column);
						any = TRUE;
					}
				}
			}
			for (y = 0; y < CELL; y++)
				put_u16(cell + y * 2, rows[y]);
			if (any)
				drawn++;
			break;
		}
		put_u16(out + 4 + i * 4 + 2, (guint16)width);
	}
	UnloadFontData(glyphs, count);
	if (drawn == 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    "the outline font has none of the FNT's characters");
		return NULL;
	}
	return g_bytes_new_take(g_steal_pointer(&out), total);
}
