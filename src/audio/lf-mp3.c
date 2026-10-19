/*
 * lf-mp3.c - MPEG audio files: probing and decoding replacement audio
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The frame header (ISO/IEC 11172-3 2.4.1.3): 11 bits of sync, the
 * version (MPEG 1, 2 or 2.5), the layer, a bitrate and a sample rate
 * index, the padding bit and the channel mode.  The probe skips an ID3v2
 * tag, finds the first valid header and walks frame to frame by the
 * computed frame length; a Xing/Info or VBRI header frame counts like
 * any frame (its samples are a few frames of silence at most).  The
 * decoder is libregnum's LrgWaveData (raylib's dr_mp3, unmodified).
 */

#include "librefall.h"

#include <libregnum.h>
#include <string.h>

/* bitrates in kbit/s: [MPEG 1 / MPEG 2 and 2.5][layer 1 .. 3][index] */
static const guint bitrates[2][3][16] = {
	{
		{ 0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448, 0 },
		{ 0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 0 },
		{ 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 }
	},
	{
		{ 0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256, 0 },
		{ 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0 },
		{ 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0 }
	}
};

/* sample rates: [version: 0 MPEG 1, 1 MPEG 2, 2 MPEG 2.5][index] */
static const guint rates[3][3] = {
	{ 44100, 48000, 32000 },
	{ 22050, 24000, 16000 },
	{ 11025, 12000, 8000 }
};

/*
 * parse_header:
 * One frame header at @p (4 bytes): the sample rate, channels, samples
 * per frame and the frame length in bytes; FALSE when it is not a valid
 * header (bad sync, reserved version or layer, free-format or bad
 * bitrate, reserved rate).
 */
static gboolean
parse_header(
	const guint8 *p,
	guint        *rate,
	guint        *channels,
	guint        *samples,
	gsize        *length
){
	guint version_bits;
	guint layer_bits;
	guint bitrate_index;
	guint rate_index;
	guint padding;
	guint version;
	guint layer;
	guint bitrate;

	if (p[0] != 0xff || (p[1] & 0xe0) != 0xe0)
		return FALSE;
	version_bits = (p[1] >> 3) & 3;
	layer_bits = (p[1] >> 1) & 3;
	bitrate_index = (p[2] >> 4) & 15;
	rate_index = (p[2] >> 2) & 3;
	padding = (p[2] >> 1) & 1;
	if (version_bits == 1 || layer_bits == 0 || bitrate_index == 0 || bitrate_index == 15 ||
	    rate_index == 3)
		return FALSE;
	/* 3: MPEG 1, 2: MPEG 2, 0: MPEG 2.5 */
	version = version_bits == 3 ? 0 : version_bits == 2 ? 1 : 2;
	layer = 4 - layer_bits;
	bitrate = bitrates[version == 0 ? 0 : 1][layer - 1][bitrate_index] * 1000;
	*rate = rates[version][rate_index];
	*channels = ((p[3] >> 6) & 3) == 3 ? 1 : 2;
	if (layer == 1) {
		*samples = 384;
		*length = (gsize)(12 * bitrate / *rate + padding) * 4;
	} else if (layer == 3 && version != 0) {
		*samples = 576;
		*length = (gsize)(72 * bitrate / *rate + padding);
	} else {
		*samples = 1152;
		*length = (gsize)(144 * bitrate / *rate + padding);
	}
	return *length >= 4;
}

gboolean
lf_mp3_probe(
	GBytes   *data,
	guint    *out_rate,
	guint    *out_channels,
	gdouble  *out_duration,
	GError  **error
){
	const guint8 *bytes;
	gsize size;
	gsize offset;
	guint rate;
	guint channels;
	guint samples;
	gsize length;
	guint64 total;
	gsize scan;

	g_return_val_if_fail(data != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	bytes = (const guint8 *)g_bytes_get_data(data, &size);
	offset = 0;

	/* --- 1. an ID3v2 tag: "ID3", version, flags, 4 syncsafe size bytes --- */
	if (size >= 10 && memcmp(bytes, "ID3", 3) == 0) {
		offset = 10 + ((gsize)(bytes[6] & 0x7f) << 21 | (gsize)(bytes[7] & 0x7f) << 14 |
		               (gsize)(bytes[8] & 0x7f) << 7 | (gsize)(bytes[9] & 0x7f));
		if ((bytes[5] & 0x10) != 0)
			offset += 10;
	}

	/* --- 2. the first frame: a valid header followed by another one --- */
	rate = channels = samples = 0;
	length = 0;
	for (scan = offset; scan + 4 <= size && scan < offset + 65536; scan++) {
		guint r;
		guint c;
		guint s;
		gsize l;

		if (!parse_header(bytes + scan, &r, &c, &s, &l))
			continue;
		if (scan + l + 4 <= size) {
			guint r2;
			guint c2;
			guint s2;
			gsize l2;

			if (!parse_header(bytes + scan + l, &r2, &c2, &s2, &l2) || r2 != r)
				continue;
		} else if (scan + l > size + 1) {
			continue;
		}
		rate = r;
		channels = c;
		samples = s;
		length = l;
		offset = scan;
		break;
	}
	if (rate == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not an MPEG audio file (no frame)");
		return FALSE;
	}

	/* --- 3. walk the frames: the stream's length in samples --- */
	total = 0;
	while (offset + 4 <= size) {
		guint r;
		guint c;
		guint s;
		gsize l;

		if (!parse_header(bytes + offset, &r, &c, &s, &l) || r != rate)
			break;
		total += s;
		offset += l;
	}
	(void)length;
	(void)samples;
	if (out_rate != NULL)
		*out_rate = rate;
	if (out_channels != NULL)
		*out_channels = channels;
	if (out_duration != NULL)
		*out_duration = (gdouble)total / (gdouble)rate;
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
lf_pcm_to_wav(
	const gfloat *samples,
	gsize         count,
	guint         rate,
	guint         channels
){
	GByteArray *b;
	guint32 data_size;
	gsize i;

	g_return_val_if_fail(samples != NULL || count == 0, NULL);

	/* RIFF WAVE, 16-bit PCM */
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

GBytes *
lf_mp3_to_wav(
	GBytes  *data,
	GError **error
){
	g_autoptr(LrgWaveData) wave = NULL;
	g_autoptr(GError) local = NULL;
	g_autofree gfloat *samples = NULL;
	gsize count;
	guint rate;
	guint channels;

	g_return_val_if_fail(data != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	/* the probe first: the decoder is not meant for hostile input */
	if (!lf_mp3_probe(data, &rate, &channels, NULL, error))
		return NULL;

	wave = lrg_wave_data_new_from_memory(".mp3", (const guint8 *)g_bytes_get_data(data, NULL),
	                                     g_bytes_get_size(data), &local);
	if (wave == NULL || !lrg_wave_data_is_valid(wave) || lrg_wave_data_get_frame_count(wave) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the MPEG audio does not decode%s%s",
		            local != NULL ? ": " : "", local != NULL ? local->message : "");
		return NULL;
	}
	rate = lrg_wave_data_get_sample_rate(wave);
	channels = lrg_wave_data_get_channels(wave);
	samples = lrg_wave_data_get_samples(wave, &count);
	if (samples == NULL || count == 0 || count > (gsize)(G_MAXUINT32 / 2 - 64)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the MPEG audio has no samples");
		return NULL;
	}
	return lf_pcm_to_wav(samples, count, rate, channels);
}
