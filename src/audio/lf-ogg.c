/*
 * lf-ogg.c - Ogg Vorbis files: probing and decoding replacement audio
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The probe walks the Ogg pages (RFC 3533: "OggS", version 0, header
 * type, 64-bit granule position, serial, sequence, CRC, segment table)
 * and reads the Vorbis identification header of the first packet
 * (Vorbis I specification, section 4.2.2).  It does not check the page
 * CRCs: decoding does that when the file is played.  The decoder is
 * libregnum's LrgWaveData (raylib's stb_vorbis, unmodified).
 */

#include "librefall.h"

#include <libregnum.h>
#include <string.h>

/* the fixed part of an Ogg page header */
#define OGG_HEADER_SIZE  (27)
/* the Vorbis identification header: type, "vorbis", version, channels, rate */
#define VORBIS_ID_SIZE   (30)

static guint32
read_u32(const guint8 *p)
{
	return (guint32)p[0] | (guint32)p[1] << 8 | (guint32)p[2] << 16 | (guint32)p[3] << 24;
}

static guint64
read_u64(const guint8 *p)
{
	return (guint64)read_u32(p) | (guint64)read_u32(p + 4) << 32;
}

/*
 * lf_ogg_vorbis_probe:
 * 1. the first page: "OggS", version 0, and its first packet the Vorbis
 *    identification header with channels and rate;
 * 2. every page after it, to the end: the last granule position of the
 *    first stream is its length in samples.
 */
gboolean
lf_ogg_vorbis_probe(
	GBytes   *data,
	guint    *out_rate,
	guint    *out_channels,
	gdouble  *out_duration,
	GError  **error
){
	const guint8 *bytes;
	gsize size;
	gsize offset;
	guint32 serial;
	guint32 rate;
	guint channels;
	guint64 granule;
	gboolean first;

	g_return_val_if_fail(data != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	bytes = (const guint8 *)g_bytes_get_data(data, &size);
	serial = 0;
	rate = 0;
	channels = 0;
	granule = 0;
	first = TRUE;
	offset = 0;

	while (offset < size) {
		const guint8 *page;
		gsize segments;
		gsize payload;
		gsize i;

		page = bytes + offset;
		if (size - offset < OGG_HEADER_SIZE || memcmp(page, "OggS", 4) != 0 || page[4] != 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            first ? "not an Ogg file" : "broken Ogg page at byte %" G_GSIZE_FORMAT,
			            offset);
			return FALSE;
		}
		segments = page[26];
		if (size - offset < OGG_HEADER_SIZE + segments) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "truncated Ogg page at byte %" G_GSIZE_FORMAT, offset);
			return FALSE;
		}
		payload = 0;
		for (i = 0; i < segments; i++)
			payload += page[OGG_HEADER_SIZE + i];
		if (size - offset - OGG_HEADER_SIZE - segments < payload) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "truncated Ogg page at byte %" G_GSIZE_FORMAT, offset);
			return FALSE;
		}

		/* --- 1. the identification header --- */
		if (first) {
			const guint8 *id;

			id = page + OGG_HEADER_SIZE + segments;
			if (payload < VORBIS_ID_SIZE || id[0] != 0x01 || memcmp(id + 1, "vorbis", 6) != 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "an Ogg file without a Vorbis stream");
				return FALSE;
			}
			channels = id[11];
			rate = read_u32(id + 12);
			if (read_u32(id + 7) != 0 || channels == 0 || rate == 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "a Vorbis stream with %u channels at %u Hz (version %u)",
				            channels, rate, read_u32(id + 7));
				return FALSE;
			}
			serial = read_u32(page + 14);
			first = FALSE;
		}

		/* --- 2. the stream's position (-1: no packet ends here) --- */
		if (read_u32(page + 14) == serial && read_u64(page + 6) != G_MAXUINT64)
			granule = read_u64(page + 6);
		offset += OGG_HEADER_SIZE + segments + payload;
	}

	if (first) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "an empty Ogg file");
		return FALSE;
	}
	if (out_rate != NULL)
		*out_rate = rate;
	if (out_channels != NULL)
		*out_channels = channels;
	if (out_duration != NULL)
		*out_duration = (gdouble)granule / (gdouble)rate;
	return TRUE;
}

/* appends a little-endian value of @n bytes */
static void
put_le(
	GByteArray *b,
	guint32     value,
	guint       n
){
	guint8 bytes[4];
	guint i;

	for (i = 0; i < n; i++)
		bytes[i] = (guint8)((value >> (8 * i)) & 0xff);
	g_byte_array_append(b, bytes, n);
}

GBytes *
lf_ogg_vorbis_to_wav(
	GBytes  *data,
	GError **error
){
	g_autoptr(LrgWaveData) wave = NULL;
	g_autoptr(GError) local = NULL;
	g_autofree gfloat *samples = NULL;
	GByteArray *b;
	gsize count;
	gsize i;
	guint rate;
	guint channels;
	guint32 data_size;

	g_return_val_if_fail(data != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	/* the probe first: stb_vorbis is not meant for hostile input */
	if (!lf_ogg_vorbis_probe(data, &rate, &channels, NULL, error))
		return NULL;

	wave = lrg_wave_data_new_from_memory(".ogg", (const guint8 *)g_bytes_get_data(data, NULL),
	                                     g_bytes_get_size(data), &local);
	if (wave == NULL || !lrg_wave_data_is_valid(wave) || lrg_wave_data_get_frame_count(wave) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the Vorbis audio does not decode%s%s",
		            local != NULL ? ": " : "", local != NULL ? local->message : "");
		return NULL;
	}
	rate = lrg_wave_data_get_sample_rate(wave);
	channels = lrg_wave_data_get_channels(wave);
	samples = lrg_wave_data_get_samples(wave, &count);
	if (samples == NULL || count == 0 || count > (gsize)(G_MAXUINT32 / 2 - 64)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the Vorbis audio has no samples");
		return NULL;
	}

	/* RIFF WAVE, 16-bit PCM, the decoded rate and channels */
	data_size = (guint32)(count * 2);
	b = g_byte_array_sized_new(44 + data_size);
	g_byte_array_append(b, (const guint8 *)"RIFF", 4);
	put_le(b, 36 + data_size, 4);
	g_byte_array_append(b, (const guint8 *)"WAVEfmt ", 8);
	put_le(b, 16, 4);
	put_le(b, 1, 2);
	put_le(b, channels, 2);
	put_le(b, rate, 4);
	put_le(b, rate * channels * 2, 4);
	put_le(b, channels * 2, 2);
	put_le(b, 16, 2);
	g_byte_array_append(b, (const guint8 *)"data", 4);
	put_le(b, data_size, 4);
	for (i = 0; i < count; i++) {
		gfloat v;
		gint16 s;

		v = CLAMP(samples[i], -1.0f, 1.0f);
		s = (gint16)(v * 32767.0f);
		put_le(b, (guint32)(guint16)s, 2);
	}
	return g_byte_array_free_to_bytes(b);
}
