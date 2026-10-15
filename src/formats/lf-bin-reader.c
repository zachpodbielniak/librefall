/*
 * lf-bin-reader.c - bounds-checked little-endian reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#include <string.h>

void
lf_bin_reader_init(
	LfBinReader  *reader,
	const guint8 *data,
	gsize         length
){
	reader->data = data;
	reader->length = data != NULL ? length : 0;
	reader->pos = 0;
	reader->failed = FALSE;
}

gboolean
lf_bin_reader_seek(
	LfBinReader *reader,
	gsize        offset
){
	if (offset > reader->length) {
		reader->failed = TRUE;
		return FALSE;
	}
	reader->pos = offset;
	return TRUE;
}

gboolean
lf_bin_reader_skip(
	LfBinReader *reader,
	gsize        count
){
	if (count > reader->length - reader->pos) {
		reader->failed = TRUE;
		reader->pos = reader->length;
		return FALSE;
	}
	reader->pos += count;
	return TRUE;
}

gsize
lf_bin_reader_tell(const LfBinReader *reader)
{
	return reader->pos;
}

gsize
lf_bin_reader_remaining(const LfBinReader *reader)
{
	return reader->length - reader->pos;
}

gboolean
lf_bin_reader_ok(const LfBinReader *reader)
{
	return !reader->failed;
}

const guint8 *
lf_bin_reader_bytes(
	LfBinReader *reader,
	gsize        count
){
	const guint8 *p;

	/* written as a subtraction so a huge count cannot overflow */
	if (count > reader->length - reader->pos) {
		reader->failed = TRUE;
		reader->pos = reader->length;
		return NULL;
	}
	p = reader->data + reader->pos;
	reader->pos += count;
	return p;
}

guint8
lf_bin_reader_u8(LfBinReader *reader)
{
	const guint8 *p;

	p = lf_bin_reader_bytes(reader, 1);
	return p != NULL ? p[0] : 0;
}

gint8
lf_bin_reader_i8(LfBinReader *reader)
{
	return (gint8)lf_bin_reader_u8(reader);
}

guint16
lf_bin_reader_u16(LfBinReader *reader)
{
	const guint8 *p;

	p = lf_bin_reader_bytes(reader, 2);
	if (p == NULL)
		return 0;
	return (guint16)(p[0] | ((guint16)p[1] << 8));
}

gint16
lf_bin_reader_i16(LfBinReader *reader)
{
	return (gint16)lf_bin_reader_u16(reader);
}

guint32
lf_bin_reader_u32(LfBinReader *reader)
{
	const guint8 *p;

	p = lf_bin_reader_bytes(reader, 4);
	if (p == NULL)
		return 0;
	return (guint32)p[0] | ((guint32)p[1] << 8) |
	       ((guint32)p[2] << 16) | ((guint32)p[3] << 24);
}

gint32
lf_bin_reader_i32(LfBinReader *reader)
{
	return (gint32)lf_bin_reader_u32(reader);
}

gfloat
lf_bin_reader_f32(LfBinReader *reader)
{
	guint32 bits;
	gfloat value;

	/* memcpy is the defined way to reinterpret the bits */
	bits = lf_bin_reader_u32(reader);
	memcpy(&value, &bits, sizeof(value));
	return value;
}

gchar *
lf_bin_reader_fixed_string(
	LfBinReader *reader,
	gsize        size
){
	const guint8 *p;
	gsize len;

	p = lf_bin_reader_bytes(reader, size);
	if (p == NULL)
		return g_strdup("");

	len = 0;
	while (len < size && p[len] != '\0')
		len++;
	return g_strndup((const gchar *)p, len);
}

gboolean
lf_bin_reader_check(
	const LfBinReader  *reader,
	const gchar        *what,
	GError            **error
){
	if (!reader->failed)
		return TRUE;

	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "%s: data truncated or offset out of range", what);
	return FALSE;
}
