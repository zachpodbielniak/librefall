/*
 * lf-unity-texture.c - Texture2D pixel decoding and FSB5 sound banks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Texture2D: Unity stores the top mip first and rows bottom-up (its
 * texture origin is the bottom-left corner), for block-compressed
 * formats too, so every format decodes as stored and the result is
 * flipped once.  DXT1 / DXT5 are the S3TC block formats (BC1 / BC3).
 *
 * FSB5: FMOD's sound bank, which Unity uses for AudioClip resources.
 * Header (little endian): "FSB5", version, sample count, sample header
 * size, name table size, data size, codec; 60 bytes in version 1, 64 in
 * version 0.  Each sample header is a 64-bit field (bit 0: extra chunks
 * follow, bits 1-4: rate index, bits 5-6: channel code, bits 7-33: data
 * offset / 32, bits 34-63: sample frames) followed by its chunks (bit 0:
 * another follows, bits 1-24: size, bits 25-31: type; 1 = channels,
 * 2 = rate).  Layout as documented by the open FSB tools.
 */

#include "librefall.h"
#include "formats/lf-unity-private.h"

#include <string.h>

/* ------------------------------------------------------------------ */
/* textures                                                           */
/* ------------------------------------------------------------------ */

const gchar *
lf_unity_texture_format_name(gint format)
{
	switch (format) {
	case LF_UNITY_TEX_ALPHA8:         return "Alpha8";
	case LF_UNITY_TEX_ARGB4444:       return "ARGB4444";
	case LF_UNITY_TEX_RGB24:          return "RGB24";
	case LF_UNITY_TEX_RGBA32:         return "RGBA32";
	case LF_UNITY_TEX_ARGB32:         return "ARGB32";
	case LF_UNITY_TEX_RGB565:         return "RGB565";
	case LF_UNITY_TEX_DXT1:           return "DXT1";
	case LF_UNITY_TEX_DXT5:           return "DXT5";
	case LF_UNITY_TEX_RGBA4444:       return "RGBA4444";
	case LF_UNITY_TEX_BGRA32:         return "BGRA32";
	case LF_UNITY_TEX_DXT1_CRUNCHED:  return "DXT1Crunched";
	case LF_UNITY_TEX_DXT5_CRUNCHED:  return "DXT5Crunched";
	default:                          return NULL;
	}
}

gsize
lf_unity_texture_level_size(
	gint  format,
	guint width,
	guint height
){
	gsize pixels;

	if (width == 0 || height == 0 || width > 16384 || height > 16384)
		return 0;
	pixels = (gsize)width * height;
	switch (format) {
	case LF_UNITY_TEX_ALPHA8:
		return pixels;
	case LF_UNITY_TEX_ARGB4444:
	case LF_UNITY_TEX_RGBA4444:
	case LF_UNITY_TEX_RGB565:
		return pixels * 2;
	case LF_UNITY_TEX_RGB24:
		return pixels * 3;
	case LF_UNITY_TEX_RGBA32:
	case LF_UNITY_TEX_ARGB32:
	case LF_UNITY_TEX_BGRA32:
		return pixels * 4;
	case LF_UNITY_TEX_DXT1:
		return (gsize)((width + 3) / 4) * ((height + 3) / 4) * 8;
	case LF_UNITY_TEX_DXT5:
		return (gsize)((width + 3) / 4) * ((height + 3) / 4) * 16;
	default:
		return 0;
	}
}

/* expands an RGB565 colour to 8 bits per channel */
static void
rgb565(
	guint16  v,
	guint8  *out
){
	guint r;
	guint g;
	guint b;

	r = (v >> 11) & 0x1f;
	g = (v >> 5) & 0x3f;
	b = v & 0x1f;
	out[0] = (guint8)((r << 3) | (r >> 2));
	out[1] = (guint8)((g << 2) | (g >> 4));
	out[2] = (guint8)((b << 3) | (b >> 2));
	out[3] = 255;
}

/* the four colours of a BC1 colour block; @opaque forces 4-colour mode */
static void
bc1_palette(
	const guint8 *block,
	gboolean      opaque,
	guint8        palette[4][4]
){
	guint16 c0;
	guint16 c1;
	guint k;

	c0 = (guint16)(block[0] | (block[1] << 8));
	c1 = (guint16)(block[2] | (block[3] << 8));
	rgb565(c0, palette[0]);
	rgb565(c1, palette[1]);
	if (c0 > c1 || opaque) {
		for (k = 0; k < 3; k++) {
			palette[2][k] = (guint8)((2 * palette[0][k] + palette[1][k]) / 3);
			palette[3][k] = (guint8)((palette[0][k] + 2 * palette[1][k]) / 3);
		}
		palette[2][3] = 255;
		palette[3][3] = 255;
	} else {
		for (k = 0; k < 3; k++) {
			palette[2][k] = (guint8)((palette[0][k] + palette[1][k]) / 2);
			palette[3][k] = 0;
		}
		palette[2][3] = 255;
		palette[3][3] = 0;
	}
}

gboolean
lf_dxt_decode(
	gboolean      dxt5,
	const guint8 *blocks,
	gsize         length,
	guint         width,
	guint         height,
	guint8       *rgba
){
	guint bw;
	guint bh;
	guint bx;
	guint by;
	gsize block_size;

	bw = (width + 3) / 4;
	bh = (height + 3) / 4;
	block_size = dxt5 ? 16 : 8;
	if (length < (gsize)bw * bh * block_size)
		return FALSE;

	for (by = 0; by < bh; by++) {
		for (bx = 0; bx < bw; bx++) {
			const guint8 *block;
			const guint8 *colour;
			guint8 palette[4][4];
			guint8 alpha[8];
			guint64 alpha_bits;
			guint32 indices;
			guint px;
			guint py;
			guint k;

			block = blocks + ((gsize)by * bw + bx) * block_size;
			colour = dxt5 ? block + 8 : block;
			bc1_palette(colour, dxt5, palette);
			indices = (guint32)colour[4] | ((guint32)colour[5] << 8) |
			          ((guint32)colour[6] << 16) | ((guint32)colour[7] << 24);

			alpha_bits = 0;
			if (dxt5) {
				alpha[0] = block[0];
				alpha[1] = block[1];
				if (alpha[0] > alpha[1]) {
					for (k = 2; k < 8; k++)
						alpha[k] = (guint8)(((8 - k) * alpha[0] + (k - 1) * alpha[1]) / 7);
				} else {
					for (k = 2; k < 6; k++)
						alpha[k] = (guint8)(((6 - k) * alpha[0] + (k - 1) * alpha[1]) / 5);
					alpha[6] = 0;
					alpha[7] = 255;
				}
				for (k = 0; k < 6; k++)
					alpha_bits |= (guint64)block[2 + k] << (8 * k);
			}

			for (py = 0; py < 4; py++) {
				for (px = 0; px < 4; px++) {
					guint x;
					guint y;
					guint idx;
					guint8 *out;

					x = bx * 4 + px;
					y = by * 4 + py;
					if (x >= width || y >= height)
						continue;
					idx = (indices >> (2 * (py * 4 + px))) & 3;
					out = rgba + ((gsize)y * width + x) * 4;
					memcpy(out, palette[idx], 4);
					if (dxt5)
						out[3] = alpha[(alpha_bits >> (3 * (py * 4 + px))) & 7];
				}
			}
		}
	}
	return TRUE;
}

GBytes *
lf_unity_texture_decode(
	gint           format,
	guint          width,
	guint          height,
	const guint8  *data,
	gsize          length,
	GError       **error
){
	g_autofree guint8 *rgba = NULL;
	g_autofree guint8 *row = NULL;
	gsize need;
	gsize pixels;
	gsize i;
	guint y;

	need = lf_unity_texture_level_size(format, width, height);
	if (need == 0) {
		const gchar *name;

		name = lf_unity_texture_format_name(format);
		if (width == 0 || height == 0 || width > 16384 || height > 16384)
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "texture size %ux%u is not plausible", width, height);
		else
			g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
			            "texture format %s (%d) is not decoded", name != NULL ? name : "?", format);
		return NULL;
	}
	if (data == NULL || length < need) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "texture pixels truncated: %" G_GSIZE_FORMAT " of %" G_GSIZE_FORMAT " bytes",
		            data == NULL ? 0 : length, need);
		return NULL;
	}

	pixels = (gsize)width * height;
	rgba = (guint8 *)g_malloc(pixels * 4);
	switch (format) {
	case LF_UNITY_TEX_ALPHA8:
		for (i = 0; i < pixels; i++) {
			rgba[i * 4 + 0] = 255;
			rgba[i * 4 + 1] = 255;
			rgba[i * 4 + 2] = 255;
			rgba[i * 4 + 3] = data[i];
		}
		break;
	case LF_UNITY_TEX_RGB24:
		for (i = 0; i < pixels; i++) {
			memcpy(rgba + i * 4, data + i * 3, 3);
			rgba[i * 4 + 3] = 255;
		}
		break;
	case LF_UNITY_TEX_RGBA32:
		memcpy(rgba, data, pixels * 4);
		break;
	case LF_UNITY_TEX_ARGB32:
		for (i = 0; i < pixels; i++) {
			rgba[i * 4 + 0] = data[i * 4 + 1];
			rgba[i * 4 + 1] = data[i * 4 + 2];
			rgba[i * 4 + 2] = data[i * 4 + 3];
			rgba[i * 4 + 3] = data[i * 4 + 0];
		}
		break;
	case LF_UNITY_TEX_BGRA32:
		for (i = 0; i < pixels; i++) {
			rgba[i * 4 + 0] = data[i * 4 + 2];
			rgba[i * 4 + 1] = data[i * 4 + 1];
			rgba[i * 4 + 2] = data[i * 4 + 0];
			rgba[i * 4 + 3] = data[i * 4 + 3];
		}
		break;
	case LF_UNITY_TEX_RGB565:
		for (i = 0; i < pixels; i++)
			rgb565((guint16)(data[i * 2] | (data[i * 2 + 1] << 8)), rgba + i * 4);
		break;
	case LF_UNITY_TEX_ARGB4444:
	case LF_UNITY_TEX_RGBA4444:
		for (i = 0; i < pixels; i++) {
			guint16 v;
			guint n[4];
			guint k;

			v = (guint16)(data[i * 2] | (data[i * 2 + 1] << 8));
			for (k = 0; k < 4; k++)
				n[k] = (v >> (4 * k)) & 0xf;
			/* nibbles from the low end: ARGB4444 = B G R A, RGBA4444 = A B G R */
			if (format == LF_UNITY_TEX_ARGB4444) {
				rgba[i * 4 + 0] = (guint8)(n[2] * 17);
				rgba[i * 4 + 1] = (guint8)(n[1] * 17);
				rgba[i * 4 + 2] = (guint8)(n[0] * 17);
				rgba[i * 4 + 3] = (guint8)(n[3] * 17);
			} else {
				rgba[i * 4 + 0] = (guint8)(n[3] * 17);
				rgba[i * 4 + 1] = (guint8)(n[2] * 17);
				rgba[i * 4 + 2] = (guint8)(n[1] * 17);
				rgba[i * 4 + 3] = (guint8)(n[0] * 17);
			}
		}
		break;
	case LF_UNITY_TEX_DXT1:
	case LF_UNITY_TEX_DXT5:
		if (!lf_dxt_decode(format == LF_UNITY_TEX_DXT5, data, length, width, height, rgba)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "DXT blocks truncated");
			return NULL;
		}
		break;
	default:
		g_assert_not_reached();
	}

	/* bottom-up to top-down */
	row = (guint8 *)g_malloc((gsize)width * 4);
	for (y = 0; y < height / 2; y++) {
		guint8 *a;
		guint8 *b;

		a = rgba + (gsize)y * width * 4;
		b = rgba + (gsize)(height - 1 - y) * width * 4;
		memcpy(row, a, (gsize)width * 4);
		memcpy(a, b, (gsize)width * 4);
		memcpy(b, row, (gsize)width * 4);
	}

	return g_bytes_new_take(g_steal_pointer(&rgba), pixels * 4);
}

/* ------------------------------------------------------------------ */
/* FSB5                                                               */
/* ------------------------------------------------------------------ */

const gchar *
lf_fsb5_codec_name(guint32 mode)
{
	switch (mode) {
	case LF_FSB5_PCM8:     return "pcm8";
	case LF_FSB5_PCM16:    return "pcm16";
	case LF_FSB5_PCM24:    return "pcm24";
	case LF_FSB5_PCM32:    return "pcm32";
	case LF_FSB5_PCMFLOAT: return "pcmfloat";
	case 6:                return "gcadpcm";
	case LF_FSB5_IMAADPCM: return "imaadpcm";
	case 8:                return "vag";
	case 9:                return "hevag";
	case 10:               return "xma";
	case LF_FSB5_MPEG:     return "mpeg";
	case 12:               return "celt";
	case 13:               return "at9";
	case 14:               return "xwma";
	case LF_FSB5_VORBIS:   return "vorbis";
	default:               return "unknown";
	}
}

static void
put_u16(
	GByteArray *b,
	guint16     v
){
	guint8 p[2];

	p[0] = (guint8)(v & 0xff);
	p[1] = (guint8)(v >> 8);
	g_byte_array_append(b, p, 2);
}

static void
put_u32(
	GByteArray *b,
	guint32     v
){
	guint8 p[4];
	guint k;

	for (k = 0; k < 4; k++)
		p[k] = (guint8)((v >> (8 * k)) & 0xff);
	g_byte_array_append(b, p, 4);
}

/* a canonical 44-byte header PCM / IEEE float WAV file */
static GBytes *
make_wav(
	const guint8 *pcm,
	gsize         length,
	guint         channels,
	guint         rate,
	guint         bits,
	gboolean      is_float
){
	GByteArray *b;
	guint block_align;

	block_align = channels * (bits / 8);
	b = g_byte_array_sized_new((guint)(length + 44));
	g_byte_array_append(b, (const guint8 *)"RIFF", 4);
	put_u32(b, (guint32)(36 + length));
	g_byte_array_append(b, (const guint8 *)"WAVEfmt ", 8);
	put_u32(b, 16);
	put_u16(b, is_float ? 3 : 1);
	put_u16(b, (guint16)channels);
	put_u32(b, rate);
	put_u32(b, rate * block_align);
	put_u16(b, (guint16)block_align);
	put_u16(b, (guint16)bits);
	g_byte_array_append(b, (const guint8 *)"data", 4);
	put_u32(b, (guint32)length);
	g_byte_array_append(b, pcm, (guint)length);
	return g_byte_array_free_to_bytes(b);
}

GBytes *
lf_fsb5_extract(
	const guint8  *data,
	gsize          length,
	const gchar  **out_extension,
	guint32       *out_codec,
	GError       **error
){
	static const guint rates[] = {
		4000, 8000, 11000, 11025, 16000, 22050, 24000, 32000, 44100, 48000, 96000
	};
	static const guint channel_codes[] = { 1, 2, 6, 8 };
	LfUnityReader r;
	guint32 version;
	guint32 samples;
	guint32 header_size;
	guint32 names_size;
	guint32 data_size;
	guint32 codec;
	gsize base;
	gsize data_start;
	guint64 field;
	guint channels;
	guint rate;
	guint rate_index;
	guint64 offset;
	guint64 end;
	gboolean more;

	if (out_extension != NULL)
		*out_extension = NULL;
	if (out_codec != NULL)
		*out_codec = 0;

	lf_unity_reader_init(&r, data, length, FALSE);
	if (length < 4 || memcmp(data, "FSB5", 4) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not an FSB5 sound bank");
		return NULL;
	}
	(void)lf_unity_reader_skip(&r, 4);
	version = lf_unity_reader_u32(&r);
	samples = lf_unity_reader_u32(&r);
	header_size = lf_unity_reader_u32(&r);
	names_size = lf_unity_reader_u32(&r);
	data_size = lf_unity_reader_u32(&r);
	codec = lf_unity_reader_u32(&r);
	if (r.failed || version > 1) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "FSB5 header truncated or version %u", version);
		return NULL;
	}
	if (out_codec != NULL)
		*out_codec = codec;
	base = version == 1 ? 0x3c : 0x40;
	if (samples == 0 || base + (guint64)header_size + names_size + data_size > length ||
	    header_size < 8) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "FSB5 bank of %u samples does not fit its %" G_GSIZE_FORMAT " bytes",
		            samples, length);
		return NULL;
	}
	data_start = base + header_size + names_size;

	/* the first sample's header and its chunks */
	(void)lf_unity_reader_seek(&r, base);
	field = lf_unity_reader_u64(&r);
	more = (field & 1) != 0;
	rate_index = (guint)((field >> 1) & 0xf);
	rate = rate_index < G_N_ELEMENTS(rates) ? rates[rate_index] : 44100;
	channels = channel_codes[(field >> 5) & 3];
	offset = ((field >> 7) & 0x7ffffff) * 32;
	while (more && !r.failed) {
		guint32 chunk;
		guint32 size;
		guint type;
		gsize at;

		chunk = lf_unity_reader_u32(&r);
		more = (chunk & 1) != 0;
		size = (chunk >> 1) & 0xffffff;
		type = (chunk >> 25) & 0x7f;
		at = r.pos;
		if (type == 1 && size >= 1)
			channels = lf_unity_reader_u8(&r);
		else if (type == 2 && size >= 4)
			rate = lf_unity_reader_u32(&r);
		(void)lf_unity_reader_seek(&r, at);
		(void)lf_unity_reader_skip(&r, size);
	}
	if (r.failed || r.pos > base + header_size) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "FSB5 sample header truncated");
		return NULL;
	}

	/* the sample ends where the second one starts, or with the data */
	end = data_size;
	if (samples > 1) {
		guint64 second;

		second = lf_unity_reader_u64(&r);
		if (!r.failed)
			end = ((second >> 7) & 0x7ffffff) * 32;
	}
	if (offset >= end || end > data_size || channels == 0 || rate == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "FSB5 sample data %" G_GUINT64_FORMAT " .. %" G_GUINT64_FORMAT
		            " is outside the bank's %u bytes", offset, end, data_size);
		return NULL;
	}

	switch (codec) {
	case LF_FSB5_PCM8:
	case LF_FSB5_PCM16:
	case LF_FSB5_PCM24:
	case LF_FSB5_PCM32:
	case LF_FSB5_PCMFLOAT: {
		guint bits;

		bits = codec == LF_FSB5_PCM8 ? 8 : codec == LF_FSB5_PCM16 ? 16 :
		       codec == LF_FSB5_PCM24 ? 24 : 32;
		if (out_extension != NULL)
			*out_extension = "wav";
		return make_wav(data + data_start + offset, (gsize)(end - offset), channels, rate, bits,
		                codec == LF_FSB5_PCMFLOAT);
	}
	case LF_FSB5_MPEG:
		if (out_extension != NULL)
			*out_extension = "mp3";
		return g_bytes_new(data + data_start + offset, (gsize)(end - offset));
	case LF_FSB5_VORBIS:
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "Vorbis AudioClip: FMOD strips the Vorbis setup header (only its CRC "
		            "is stored), so the stream cannot be rebuilt; set the clip to PCM in "
		            "Unity or ship the .ogg / .wav as a loose file");
		return NULL;
	default:
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "AudioClip codec %s (%u) is not extracted", lf_fsb5_codec_name(codec), codec);
		return NULL;
	}
}
