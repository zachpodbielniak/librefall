/*
 * lf-test-writer.h - helpers that synthesize Daggerfall binary files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tests never depend on real game data; they build minimal, exactly
 * specified files with these little-endian writers instead.
 */

#ifndef LF_TEST_WRITER_H
#define LF_TEST_WRITER_H

#include <glib.h>

G_BEGIN_DECLS

void lf_tw_u8(GByteArray *b, guint8 v);
void lf_tw_u16(GByteArray *b, guint16 v);
void lf_tw_i16(GByteArray *b, gint16 v);
void lf_tw_u32(GByteArray *b, guint32 v);
void lf_tw_i32(GByteArray *b, gint32 v);
void lf_tw_f32(GByteArray *b, gfloat v);
void lf_tw_bytes(GByteArray *b, const void *data, gsize n);
void lf_tw_zeros(GByteArray *b, gsize n);
/* NUL-padded fixed-size string */
void lf_tw_fixed(GByteArray *b, const gchar *s, gsize size);

/* overwrite a 32-bit value at @offset (for back-patched offsets) */
void lf_tw_patch_u32(GByteArray *b, gsize offset, guint32 v);
void lf_tw_patch_u16(GByteArray *b, gsize offset, guint16 v);

/*
 * lf_tw_bsa_names:
 * Builds a name-directory BSA from parallel arrays of names and record
 * payloads.
 */
GBytes *lf_tw_bsa_names(guint n, const gchar * const *names, GBytes * const *records);

/* number-directory BSA */
GBytes *lf_tw_bsa_numbers(guint n, const guint32 *ids, GBytes * const *records);

/* formats-misc: 12-byte IMG/CIF image header */
void lf_tw_img_header(GByteArray *b, gint16 x, gint16 y, gint16 w, gint16 h,
                      guint16 compression, guint16 data_length);

G_END_DECLS

#endif /* LF_TEST_WRITER_H */
