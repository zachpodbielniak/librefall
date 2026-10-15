/*
 * lf-bin-reader-private.h - bounds-checked little-endian reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every Daggerfall format is little-endian packed binary.  Readers use
 * this cursor instead of pointer arithmetic so a truncated or hostile
 * file can never read out of bounds: a read past the end sets a sticky
 * failure flag and returns zero, and the parser checks
 * lf_bin_reader_ok() after each structure to turn the failure into a
 * GError.  Not installed and not introspected.
 */

#ifndef LF_BIN_READER_PRIVATE_H
#define LF_BIN_READER_PRIVATE_H

#include <glib.h>

G_BEGIN_DECLS

typedef struct {
	const guint8 *data;
	gsize         length;
	gsize         pos;
	gboolean      failed;   /* sticky: set by any out-of-range access */
} LfBinReader;

void
lf_bin_reader_init(
	LfBinReader  *reader,
	const guint8 *data,
	gsize         length
);

/* moves to an absolute offset; offsets past the end fail */
gboolean
lf_bin_reader_seek(
	LfBinReader *reader,
	gsize        offset
);

gboolean
lf_bin_reader_skip(
	LfBinReader *reader,
	gsize        count
);

gsize
lf_bin_reader_tell(const LfBinReader *reader);

gsize
lf_bin_reader_remaining(const LfBinReader *reader);

gboolean
lf_bin_reader_ok(const LfBinReader *reader);

guint8
lf_bin_reader_u8(LfBinReader *reader);

gint8
lf_bin_reader_i8(LfBinReader *reader);

guint16
lf_bin_reader_u16(LfBinReader *reader);

gint16
lf_bin_reader_i16(LfBinReader *reader);

guint32
lf_bin_reader_u32(LfBinReader *reader);

gint32
lf_bin_reader_i32(LfBinReader *reader);

gfloat
lf_bin_reader_f32(LfBinReader *reader);

/* returns a pointer into the buffer, or NULL (and fails) when short */
const guint8 *
lf_bin_reader_bytes(
	LfBinReader *reader,
	gsize        count
);

/*
 * reads a fixed-size field holding a NUL-padded string; the result is
 * NUL-terminated at the first NUL or after @size bytes
 */
gchar *
lf_bin_reader_fixed_string(
	LfBinReader *reader,
	gsize        size
);

/* sets a "truncated" LF_ERROR_INVALID_DATA error naming @what */
gboolean
lf_bin_reader_check(
	const LfBinReader  *reader,
	const gchar        *what,
	GError            **error
);

G_END_DECLS

#endif /* LF_BIN_READER_PRIVATE_H */
