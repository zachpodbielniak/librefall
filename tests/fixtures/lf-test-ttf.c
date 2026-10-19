/*
 * lf-test-ttf.c - a minimal TrueType font writer for tests (gaps G8)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Big-endian sfnt tables written from the OpenType specification's
 * layouts; just what stb_truetype reads.  Checksums are left 0 (stb does
 * not check them).
 */

#include "fixtures/lf-test-ttf.h"

#include <string.h>

static void
u16(
	GByteArray *b,
	guint       v
){
	guint8 p[2];

	p[0] = (guint8)((v >> 8) & 0xff);
	p[1] = (guint8)(v & 0xff);
	g_byte_array_append(b, p, 2);
}

static void
u32(
	GByteArray *b,
	guint32     v
){
	u16(b, (v >> 16) & 0xffff);
	u16(b, v & 0xffff);
}

static void
pad4(GByteArray *b)
{
	while (b->len % 4 != 0) {
		guint8 zero = 0;

		g_byte_array_append(b, &zero, 1);
	}
}

/* one closed rectangle as a simple glyph */
static void
box_glyph(
	GByteArray *b,
	gint        x0,
	gint        y0,
	gint        x1,
	gint        y1
){
	u16(b, 1);                       /* one contour */
	u16(b, (guint)(guint16)x0);
	u16(b, (guint)(guint16)y0);
	u16(b, (guint)(guint16)x1);
	u16(b, (guint)(guint16)y1);
	u16(b, 3);                       /* the contour ends at point 3 */
	u16(b, 0);                       /* no instructions */
	{
		static const guint8 on[4] = { 1, 1, 1, 1 };   /* on curve, 16-bit deltas */

		g_byte_array_append(b, on, 4);
	}
	/* clockwise from the bottom left: x deltas x0, 0, +w, 0; y deltas y0, +h, 0, -h */
	u16(b, (guint)(guint16)x0);
	u16(b, 0);
	u16(b, (guint)(guint16)(x1 - x0));
	u16(b, 0);
	u16(b, (guint)(guint16)y0);
	u16(b, (guint)(guint16)(y1 - y0));
	u16(b, 0);
	u16(b, (guint)(guint16)(y0 - y1));
}

GBytes *
lf_tt_box_font(void)
{
	static const gchar *const tags[7] = { "cmap", "glyf", "head", "hhea", "hmtx", "loca", "maxp" };
	GByteArray *tables[7];
	GByteArray *out;
	guint offsets[3];
	guint32 at;
	guint i;

	for (i = 0; i < 7; i++)
		tables[i] = g_byte_array_new();

	/* glyf: .notdef empty, the box, the bar */
	offsets[0] = 0;
	box_glyph(tables[1], 100, 0, 500, 700);
	pad4(tables[1]);
	offsets[1] = tables[1]->len;
	box_glyph(tables[1], 0, 0, 200, 800);
	pad4(tables[1]);
	offsets[2] = tables[1]->len;

	/* loca (short: offsets / 2): .notdef 0..0, box 0..o1, bar o1..o2 */
	u16(tables[5], 0);
	u16(tables[5], 0);
	u16(tables[5], offsets[1] / 2);
	u16(tables[5], offsets[2] / 2);

	/* cmap: format 4, segments 33..64 -> 1, 65 -> 2, 66..126 -> 1, 0xffff */
	{
		static const guint start[4] = { 33, 65, 66, 0xffff };
		static const guint end[4] = { 64, 65, 126, 0xffff };
		static const guint glyph[4] = { 1, 2, 1, 0 };
		GByteArray *c = tables[0];
		guint seg;

		u16(c, 0);                    /* version */
		u16(c, 1);                    /* one encoding record */
		u16(c, 3);                    /* Windows */
		u16(c, 1);                    /* Unicode BMP */
		u32(c, 12);
		u16(c, 4);                    /* format */
		u16(c, 16 + 4 * 2 * 4);       /* length */
		u16(c, 0);                    /* language */
		u16(c, 4 * 2);                /* segCountX2 */
		u16(c, 8);                    /* searchRange */
		u16(c, 2);                    /* entrySelector */
		u16(c, 0);                    /* rangeShift */
		for (seg = 0; seg < 4; seg++)
			u16(c, end[seg]);
		u16(c, 0);                    /* reservedPad */
		for (seg = 0; seg < 4; seg++)
			u16(c, start[seg]);
		for (seg = 0; seg < 4; seg++)
			u16(c, seg == 3 ? 1 : (guint)(guint16)((gint)glyph[seg] - (gint)start[seg]));
		for (seg = 0; seg < 4; seg++)
			u16(c, 0);                /* idRangeOffset */
	}

	/* head */
	{
		GByteArray *h = tables[2];

		u32(h, 0x00010000);
		u32(h, 0x00010000);
		u32(h, 0);                    /* checkSumAdjustment */
		u32(h, 0x5f0f3cf5);
		u16(h, 0x000b);               /* flags */
		u16(h, 1000);                 /* unitsPerEm */
		for (i = 0; i < 4; i++)
			u32(h, 0);                /* created, modified */
		u16(h, 0);
		u16(h, (guint)(guint16)(-200));
		u16(h, 600);
		u16(h, 800);
		u16(h, 0);                    /* macStyle */
		u16(h, 8);                    /* lowestRecPPEM */
		u16(h, 2);
		u16(h, 0);                    /* indexToLocFormat: short */
		u16(h, 0);
	}
	/* hhea */
	{
		GByteArray *h = tables[3];

		u32(h, 0x00010000);
		u16(h, 800);
		u16(h, (guint)(guint16)(-200));
		u16(h, 0);
		u16(h, 600);
		u16(h, 0);
		u16(h, 0);
		u16(h, 500);
		u16(h, 1);
		u16(h, 0);
		u16(h, 0);
		for (i = 0; i < 4; i++)
			u16(h, 0);
		u16(h, 0);
		u16(h, 3);                    /* numberOfHMetrics */
	}
	/* hmtx */
	u16(tables[4], 500);
	u16(tables[4], 0);
	u16(tables[4], 600);
	u16(tables[4], 100);
	u16(tables[4], 300);
	u16(tables[4], 0);
	/* maxp 0.5 */
	u32(tables[6], 0x00005000);
	u16(tables[6], 3);

	/* the table directory, then the tables */
	out = g_byte_array_new();
	u32(out, 0x00010000);
	u16(out, 7);
	u16(out, 64);
	u16(out, 2);
	u16(out, 7 * 16 - 64);
	at = 12 + 7 * 16;
	for (i = 0; i < 7; i++) {
		g_byte_array_append(out, (const guint8 *)tags[i], 4);
		u32(out, 0);
		u32(out, at);
		u32(out, tables[i]->len);
		at += (tables[i]->len + 3) & ~3u;
	}
	for (i = 0; i < 7; i++) {
		g_byte_array_append(out, tables[i]->data, tables[i]->len);
		pad4(out);
		g_byte_array_unref(tables[i]);
	}
	return g_byte_array_free_to_bytes(out);
}
