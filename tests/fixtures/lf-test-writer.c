/*
 * lf-test-writer.c - helpers that synthesize Daggerfall binary files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "fixtures/lf-test-writer.h"

#include <string.h>

void
lf_tw_u8(GByteArray *b, guint8 v)
{
	g_byte_array_append(b, &v, 1);
}

void
lf_tw_u16(GByteArray *b, guint16 v)
{
	guint8 d[2];

	d[0] = (guint8)(v & 0xff);
	d[1] = (guint8)(v >> 8);
	g_byte_array_append(b, d, 2);
}

void
lf_tw_i16(GByteArray *b, gint16 v)
{
	lf_tw_u16(b, (guint16)v);
}

void
lf_tw_u32(GByteArray *b, guint32 v)
{
	guint8 d[4];

	d[0] = (guint8)(v & 0xff);
	d[1] = (guint8)((v >> 8) & 0xff);
	d[2] = (guint8)((v >> 16) & 0xff);
	d[3] = (guint8)(v >> 24);
	g_byte_array_append(b, d, 4);
}

void
lf_tw_i32(GByteArray *b, gint32 v)
{
	lf_tw_u32(b, (guint32)v);
}

void
lf_tw_f32(GByteArray *b, gfloat v)
{
	guint32 bits;

	memcpy(&bits, &v, sizeof(bits));
	lf_tw_u32(b, bits);
}

void
lf_tw_bytes(GByteArray *b, const void *data, gsize n)
{
	g_byte_array_append(b, (const guint8 *)data, (guint)n);
}

void
lf_tw_zeros(GByteArray *b, gsize n)
{
	gsize i;

	for (i = 0; i < n; i++)
		lf_tw_u8(b, 0);
}

void
lf_tw_fixed(GByteArray *b, const gchar *s, gsize size)
{
	gsize len;

	len = MIN(strlen(s), size);
	lf_tw_bytes(b, s, len);
	lf_tw_zeros(b, size - len);
}

void
lf_tw_patch_u32(GByteArray *b, gsize offset, guint32 v)
{
	g_assert(offset + 4 <= b->len);
	b->data[offset + 0] = (guint8)(v & 0xff);
	b->data[offset + 1] = (guint8)((v >> 8) & 0xff);
	b->data[offset + 2] = (guint8)((v >> 16) & 0xff);
	b->data[offset + 3] = (guint8)(v >> 24);
}

void
lf_tw_patch_u16(GByteArray *b, gsize offset, guint16 v)
{
	g_assert(offset + 2 <= b->len);
	b->data[offset + 0] = (guint8)(v & 0xff);
	b->data[offset + 1] = (guint8)(v >> 8);
}

GBytes *
lf_tw_bsa_names(guint n, const gchar * const *names, GBytes * const *records)
{
	GByteArray *b;
	guint i;

	b = g_byte_array_new();
	lf_tw_i16(b, (gint16)n);
	lf_tw_u16(b, 0x0100);
	for (i = 0; i < n; i++)
		lf_tw_bytes(b, g_bytes_get_data(records[i], NULL), g_bytes_get_size(records[i]));
	for (i = 0; i < n; i++) {
		lf_tw_fixed(b, names[i], 14);
		lf_tw_i32(b, (gint32)g_bytes_get_size(records[i]));
	}
	return g_byte_array_free_to_bytes(b);
}

GBytes *
lf_tw_bsa_numbers(guint n, const guint32 *ids, GBytes * const *records)
{
	GByteArray *b;
	guint i;

	b = g_byte_array_new();
	lf_tw_i16(b, (gint16)n);
	lf_tw_u16(b, 0x0200);
	for (i = 0; i < n; i++)
		lf_tw_bytes(b, g_bytes_get_data(records[i], NULL), g_bytes_get_size(records[i]));
	for (i = 0; i < n; i++) {
		lf_tw_u32(b, ids[i]);
		lf_tw_i32(b, (gint32)g_bytes_get_size(records[i]));
	}
	return g_byte_array_free_to_bytes(b);
}

void
lf_tw_img_header(GByteArray *b, gint16 x, gint16 y, gint16 w, gint16 h,
                 guint16 compression, guint16 data_length)
{
	lf_tw_i16(b, x);
	lf_tw_i16(b, y);
	lf_tw_i16(b, w);
	lf_tw_i16(b, h);
	lf_tw_u16(b, compression);
	lf_tw_u16(b, data_length);
}

/* --- media (VID, FLC, HMI) --- */

void
lf_tw_vlq(GByteArray *b, guint32 v)
{
	guint8 d[5];
	gint n;

	n = 0;
	d[n++] = (guint8)(v & 0x7f);
	v >>= 7;
	while (v > 0) {
		d[n++] = (guint8)((v & 0x7f) | 0x80);
		v >>= 7;
	}
	while (n > 0)
		lf_tw_u8(b, d[--n]);
}

void
lf_tw_vid_header(GByteArray *b, guint16 frames, guint16 width, guint16 height,
                 guint16 delay)
{
	guint i;

	lf_tw_bytes(b, "VID", 3);
	lf_tw_u16(b, 512);
	lf_tw_u16(b, frames);
	lf_tw_u16(b, width);
	lf_tw_u16(b, height);
	lf_tw_u16(b, delay);
	lf_tw_u16(b, 14);
	lf_tw_u8(b, 2);
	for (i = 0; i < 256; i++) {
		lf_tw_u8(b, (guint8)(i & 63));
		lf_tw_u8(b, (guint8)((i >> 1) & 63));
		lf_tw_u8(b, (guint8)((i >> 2) & 63));
	}
}

void
lf_tw_flc_header(GByteArray *b, guint16 frames, guint16 width, guint16 height,
                 guint32 speed_ms)
{
	gsize start;

	start = b->len;
	lf_tw_u32(b, 0);
	lf_tw_u16(b, 0xAF12);
	lf_tw_u16(b, frames);
	lf_tw_u16(b, width);
	lf_tw_u16(b, height);
	lf_tw_u16(b, 8);
	lf_tw_u16(b, 3);
	lf_tw_u32(b, speed_ms);
	lf_tw_zeros(b, 80 - (b->len - start));
	lf_tw_u32(b, 128);
	lf_tw_u32(b, 0);
	lf_tw_zeros(b, 128 - (b->len - start));
}

gsize
lf_tw_flc_frame_begin(GByteArray *b, guint16 type, guint16 chunks)
{
	gsize offset;

	offset = b->len;
	lf_tw_u32(b, 0);
	lf_tw_u16(b, type);
	lf_tw_u16(b, chunks);
	lf_tw_zeros(b, 8);
	return offset;
}

gsize
lf_tw_flc_chunk_begin(GByteArray *b, guint16 type)
{
	gsize offset;

	offset = b->len;
	lf_tw_u32(b, 0);
	lf_tw_u16(b, type);
	return offset;
}

void
lf_tw_flc_end(GByteArray *b, gsize offset)
{
	lf_tw_patch_u32(b, offset, (guint32)(b->len - offset));
}

#define TW_HMI_TRACK_TABLE   (0x172)
#define TW_HMI_TRACK_HEADER  (0xB7)

GBytes *
lf_tw_hmi_song(guint16 tps, guint n, GBytes * const *tracks)
{
	GByteArray *b;
	gsize table;
	guint i;

	b = g_byte_array_new();
	lf_tw_fixed(b, "HMI-MIDISONG061595", 0xD4);
	lf_tw_u16(b, tps);
	lf_tw_zeros(b, 0xE4 - b->len);
	lf_tw_u16(b, (guint16)n);
	lf_tw_zeros(b, TW_HMI_TRACK_TABLE - b->len);
	table = b->len;
	lf_tw_zeros(b, 4 * (gsize)n);
	for (i = 0; i < n; i++) {
		gsize start;

		start = b->len;
		lf_tw_patch_u32(b, table + 4 * (gsize)i, (guint32)start);
		lf_tw_fixed(b, "HMI-MIDITRACK", 0x57);
		lf_tw_u32(b, TW_HMI_TRACK_HEADER);
		lf_tw_zeros(b, TW_HMI_TRACK_HEADER - (b->len - start));
		lf_tw_bytes(b, g_bytes_get_data(tracks[i], NULL), g_bytes_get_size(tracks[i]));
	}
	lf_tw_zeros(b, 16);
	return g_byte_array_free_to_bytes(b);
}
