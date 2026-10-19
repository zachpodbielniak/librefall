/*
 * lf-test-ttf.h - a minimal TrueType font writer for tests (gaps G8)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef LF_TEST_TTF_H
#define LF_TEST_TTF_H

#include <glib.h>

G_BEGIN_DECLS

/*
 * lf_tt_box_font:
 *
 * A TrueType font of our own (1000 units to the em, ascender 800,
 * descender -200, so one em is the line): glyph 1, a box from x 100 to 500
 * and y 0 to 700, advance 600, for every character 33 .. 126 but 'A';
 * glyph 2 for 'A', a bar from x 0 to 200 over the whole ascent (0 .. 800),
 * advance 300.  Tables: cmap (format 4), glyf, head, hhea, hmtx, loca
 * (short), maxp (0.5).
 */
GBytes *
lf_tt_box_font(void);

G_END_DECLS

#endif /* LF_TEST_TTF_H */
