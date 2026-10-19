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

/* little-endian 32-bit store into a DDS header */
static void
dds_put_u32(
	guint8  *p,
	gsize    offset,
	guint32  v
){
	p[offset] = (guint8)(v & 0xff);
	p[offset + 1] = (guint8)((v >> 8) & 0xff);
	p[offset + 2] = (guint8)((v >> 16) & 0xff);
	p[offset + 3] = (guint8)((v >> 24) & 0xff);
}

/* "DDS " magic + DDS_HEADER (124 bytes): the layout LrgDdsImage reads */
#define DXT_DDS_HEADER_BYTES (4 + 124)

/*
 * lf_dxt_decode:
 * Wraps the blocks in a minimal DDS header (one level, FourCC DXT1 or
 * DXT5) and decodes them with libregnum's LrgDdsImage, so librefall
 * keeps a single S3TC decoder (M9 integration).  The blocks are copied
 * once into the header's buffer; textures are decoded once per bundle
 * build and cached, so the copy does not matter.
 */
gboolean
lf_dxt_decode(
	gboolean      dxt5,
	const guint8 *blocks,
	gsize         length,
	guint         width,
	guint         height,
	guint8       *rgba
){
	g_autoptr(GBytes) wrapped = NULL;
	g_autoptr(LrgDdsImage) image = NULL;
	g_autoptr(GBytes) pixels = NULL;
	guint8 *buffer;
	gsize need;
	gsize got;
	const guint8 *decoded;

	need = (gsize)((width + 3) / 4) * ((height + 3) / 4) * (dxt5 ? 16 : 8);
	if (width == 0 || height == 0 || length < need)
		return FALSE;

	buffer = (guint8 *)g_malloc0(DXT_DDS_HEADER_BYTES + need);
	dds_put_u32(buffer, 0, 0x20534444u);            /* "DDS " */
	dds_put_u32(buffer, 4, 124);                    /* dwSize */
	dds_put_u32(buffer, 8, 0x1u | 0x2u | 0x4u | 0x1000u); /* CAPS HEIGHT WIDTH PIXELFORMAT */
	dds_put_u32(buffer, 12, height);
	dds_put_u32(buffer, 16, width);
	dds_put_u32(buffer, 76, 32);                    /* DDS_PIXELFORMAT.dwSize */
	dds_put_u32(buffer, 80, 0x4u);                  /* DDPF_FOURCC */
	memcpy(buffer + 84, dxt5 ? "DXT5" : "DXT1", 4);
	dds_put_u32(buffer, 108, 0x1000u);              /* DDSCAPS_TEXTURE */
	memcpy(buffer + DXT_DDS_HEADER_BYTES, blocks, need);
	wrapped = g_bytes_new_take(buffer, DXT_DDS_HEADER_BYTES + need);

	image = lrg_dds_image_new_from_bytes(wrapped, NULL);
	if (image == NULL)
		return FALSE;
	pixels = lrg_dds_image_decode(image, 0, NULL);
	if (pixels == NULL)
		return FALSE;
	decoded = (const guint8 *)g_bytes_get_data(pixels, &got);
	if (got != (gsize)width * height * 4)
		return FALSE;
	memcpy(rgba, decoded, got);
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

/*
 * The ADPCM codecs of FSB5 banks (gaps G8), decoded to 16-bit PCM.  Each
 * channel is interleaved with the others at the codec's block size: 8
 * bytes (14 samples) for GC ADPCM, 36 bytes (65 samples) for IMA, 16 bytes
 * (28 samples) for the PlayStation formats.  The decoders return the
 * samples of every channel interleaved, ready for make_wav().
 */

/* a signed nibble */
static gint
nibble_signed(guint v)
{
	return v >= 8 ? (gint)v - 16 : (gint)v;
}

static gint16
clamp16(gint v)
{
	return (gint16)CLAMP(v, -32768, 32767);
}

/*
 * decode_gcadpcm:
 * Nintendo DSP ADPCM: 8-byte frames of a header (the high nibble picks a
 * coefficient pair of the channel's 16, the low one is the scale
 * exponent) and 14 samples; @coefs is 16 big-endian s16 per channel.
 */
static GBytes *
decode_gcadpcm(
	const guint8 *data,
	gsize         length,
	guint         channels,
	const guint8 *coefs
){
	GByteArray *out;
	gsize frames;
	gsize f;
	gint hist1[8] = { 0 };
	gint hist2[8] = { 0 };
	guint c;

	frames = length / (8 * channels);
	out = g_byte_array_sized_new((guint)(frames * 14 * channels * 2));
	for (f = 0; f < frames; f++) {
		gint16 block[8][14];

		for (c = 0; c < channels; c++) {
			const guint8 *frame;
			const guint8 *k;
			gint c1;
			gint c2;
			gint scale;
			guint i;

			frame = data + (f * channels + c) * 8;
			k = coefs + c * 32 + ((frame[0] >> 4) & 7) * 4;
			c1 = (gint16)((guint16)k[0] << 8 | k[1]);
			c2 = (gint16)((guint16)k[2] << 8 | k[3]);
			scale = 1 << (frame[0] & 15);
			for (i = 0; i < 14; i++) {
				guint byte;
				gint nib;
				gint v;

				byte = frame[1 + i / 2];
				nib = nibble_signed((i & 1) ? (byte & 15) : (byte >> 4));
				v = (((nib * scale) << 11) + 1024 + c1 * hist1[c] + c2 * hist2[c]) >> 11;
				block[c][i] = clamp16(v);
				hist2[c] = hist1[c];
				hist1[c] = block[c][i];
			}
		}
		{
			guint i;

			for (i = 0; i < 14; i++)
				for (c = 0; c < channels; c++)
					put_u16(out, (guint16)block[c][i]);
		}
	}
	return g_byte_array_free_to_bytes(out);
}

/*
 * decode_ima:
 * FMOD's IMA ADPCM: a 36-byte block per channel, in turn: a 16-bit first
 * sample, the step index and 32 bytes of 4-bit codes (low nibble first),
 * 65 samples a block.
 */
static GBytes *
decode_ima(
	const guint8 *data,
	gsize         length,
	guint         channels
){
	static const gint8 index_adjust[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };
	static const guint16 steps[89] = {
		7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55,
		60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
		337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411,
		1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
		5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500,
		20350, 22385, 24623, 27086, 29794, 32767
	};
	GByteArray *out;
	gsize blocks;
	gsize b;
	guint c;

	blocks = length / (36 * channels);
	out = g_byte_array_sized_new((guint)(blocks * 65 * channels * 2));
	for (b = 0; b < blocks; b++) {
		gint16 block[8][65];

		for (c = 0; c < channels; c++) {
			const guint8 *p;
			gint predictor;
			gint index;
			guint i;

			p = data + (b * channels + c) * 36;
			predictor = (gint16)((guint16)p[0] | (guint16)p[1] << 8);
			index = CLAMP((gint)p[2], 0, 88);
			block[c][0] = (gint16)predictor;
			for (i = 0; i < 64; i++) {
				guint code;
				gint step;
				gint diff;

				code = (i & 1) ? (guint)(p[4 + i / 2] >> 4) : (guint)(p[4 + i / 2] & 15);
				step = steps[index];
				diff = step >> 3;
				if (code & 4)
					diff += step;
				if (code & 2)
					diff += step >> 1;
				if (code & 1)
					diff += step >> 2;
				predictor = (code & 8) ? predictor - diff : predictor + diff;
				predictor = clamp16(predictor);
				index = CLAMP(index + index_adjust[code & 7], 0, 88);
				block[c][1 + i] = (gint16)predictor;
			}
		}
		{
			guint i;

			for (i = 0; i < 65; i++)
				for (c = 0; c < channels; c++)
					put_u16(out, (guint16)block[c][i]);
		}
	}
	return g_byte_array_free_to_bytes(out);
}

/*
 * decode_vag:
 * PlayStation ADPCM (VAG and HEVAG): 16-byte frames of a shift and
 * predictor byte, a flag byte and 28 samples; an end flag (1) stops the
 * channel's frame, and the predictor picks one of five filters.
 */
static GBytes *
decode_vag(
	const guint8 *data,
	gsize         length,
	guint         channels
){
	static const gint filters[5][2] = {
		{ 0, 0 }, { 60, 0 }, { 115, -52 }, { 98, -55 }, { 122, -60 }
	};
	GByteArray *out;
	gsize frames;
	gsize f;
	gint hist1[8] = { 0 };
	gint hist2[8] = { 0 };
	guint c;

	frames = length / (16 * channels);
	out = g_byte_array_sized_new((guint)(frames * 28 * channels * 2));
	for (f = 0; f < frames; f++) {
		gint16 block[8][28];

		for (c = 0; c < channels; c++) {
			const guint8 *frame;
			guint predictor;
			guint shift;
			guint i;

			frame = data + (f * channels + c) * 16;
			predictor = MIN((guint)(frame[0] >> 4), 4u);
			shift = frame[0] & 15;
			for (i = 0; i < 28; i++) {
				guint byte;
				gint nib;
				gint v;

				byte = frame[2 + i / 2];
				nib = (gint16)(((i & 1) ? (byte >> 4) : (byte & 15)) << 12);
				v = (nib >> (shift > 12 ? 9 : shift)) +
				    ((hist1[c] * filters[predictor][0] + hist2[c] * filters[predictor][1] + 32) >> 6);
				block[c][i] = clamp16(v);
				hist2[c] = hist1[c];
				hist1[c] = block[c][i];
			}
		}
		{
			guint i;

			for (i = 0; i < 28; i++)
				for (c = 0; c < channels; c++)
					put_u16(out, (guint16)block[c][i]);
		}
	}
	return g_byte_array_free_to_bytes(out);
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
	const guint8 *dsp_coefs;

	dsp_coefs = NULL;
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
		else if (type == 6 && size >= 32 && at + size <= length)
			dsp_coefs = data + at;     /* GC ADPCM: 16 big-endian s16 per channel */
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
	case LF_FSB5_GCADPCM: {
		g_autoptr(GBytes) pcm = NULL;

		if (channels > 8 || dsp_coefs == NULL || dsp_coefs + 32 * channels > data + length) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "GC ADPCM AudioClip without its coefficient chunk for %u channels", channels);
			return NULL;
		}
		pcm = decode_gcadpcm(data + data_start + offset, (gsize)(end - offset), channels,
		                     dsp_coefs);
		if (out_extension != NULL)
			*out_extension = "wav";
		return make_wav((const guint8 *)g_bytes_get_data(pcm, NULL), g_bytes_get_size(pcm),
		                channels, rate, 16, FALSE);
	}
	case LF_FSB5_IMAADPCM:
	case LF_FSB5_VAG:
	case LF_FSB5_HEVAG: {
		g_autoptr(GBytes) pcm = NULL;

		if (channels > 8) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "ADPCM AudioClip with %u channels", channels);
			return NULL;
		}
		pcm = codec == LF_FSB5_IMAADPCM
		      ? decode_ima(data + data_start + offset, (gsize)(end - offset), channels)
		      : decode_vag(data + data_start + offset, (gsize)(end - offset), channels);
		if (out_extension != NULL)
			*out_extension = "wav";
		return make_wav((const guint8 *)g_bytes_get_data(pcm, NULL), g_bytes_get_size(pcm),
		                channels, rate, 16, FALSE);
	}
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
