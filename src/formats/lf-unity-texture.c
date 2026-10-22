/*
 * lf-unity-texture.c - Texture2D pixel decoding and FSB5 sound banks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Texture2D: Unity stores the top mip first and rows bottom-up (its
 * texture origin is the bottom-left corner), for block-compressed
 * formats too, so every format decodes as stored and the result is
 * flipped once.  DXT1 / DXT5 are the S3TC block formats (BC1 / BC3);
 * BC7 (BPTC, 16 bytes per 4x4 block) is decoded by libregnum's
 * lrg_dds_decode_bc7(), which takes the bare blocks.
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
	case LF_UNITY_TEX_BC7:            return "BC7";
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
	case LF_UNITY_TEX_BC7:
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
	case LF_UNITY_TEX_BC7:
		{
			g_autoptr(GBytes) decoded = NULL;
			g_autoptr(GError) bc7_error = NULL;

			/* the level size was checked above; libregnum checks it again
			 * and reports a short buffer as LRG_DDS_ERROR_TRUNCATED */
			decoded = lrg_dds_decode_bc7(data, length, width, height, &bc7_error);
			if (decoded == NULL) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "BC7 blocks: %s",
				            bc7_error->message);
				return NULL;
			}
			memcpy(rgba, g_bytes_get_data(decoded, NULL), pixels * 4);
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

/* ------------------------------------------------------------------ */
/* Vorbis (gaps G8)                                                     */
/*                                                                      */
/* FMOD keeps a Vorbis sample's audio packets but drops its three       */
/* headers; in place of the setup header (the codebooks, floors,        */
/* residues, mappings and modes) the VORBISDATA chunk (type 11) holds   */
/* its CRC-32.  The setup headers are libvorbis encoder output (the     */
/* same for every stream of one channel count, rate and quality); they  */
/* are not shipped (the known table was extracted from FMOD), so a      */
/* player or packager puts them in the setup directory and the stream   */
/* is rebuilt as Ogg and decoded by raylib's stb_vorbis.                */

static gchar *vorbis_setup_dir = NULL;

void
lf_fsb5_set_vorbis_setup_dir(const gchar *dir)
{
	g_free(vorbis_setup_dir);
	vorbis_setup_dir = dir != NULL && dir[0] != '\0' ? g_strdup(dir) : NULL;
}

const gchar *
lf_fsb5_get_vorbis_setup_dir(void)
{
	static gchar *fallback = NULL;

	if (vorbis_setup_dir != NULL)
		return vorbis_setup_dir;
	if (fallback == NULL)
		fallback = g_build_filename(g_get_user_data_dir(), "librefall", "vorbis-setups", NULL);
	return fallback;
}

guint32
lf_crc32(
	const guint8 *data,
	gsize         length
){
	guint32 crc;
	gsize i;

	crc = 0xffffffffu;
	for (i = 0; i < length; i++) {
		guint k;

		crc ^= data[i];
		for (k = 0; k < 8; k++)
			crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
	}
	return crc ^ 0xffffffffu;
}

gchar *
lf_fsb5_vorbis_setup_path(
	const guint8 *data,
	gsize         length
){
	/* the sample header's rate index and channel code, as lf_fsb5_extract() reads them */
	static const guint rates[] = {
		4000, 8000, 11000, 11025, 16000, 22050, 24000, 32000, 44100, 48000, 96000
	};
	static const guint channel_codes[] = { 1, 2, 6, 8 };
	LfUnityReader r;
	guint32 version;
	guint32 header_size;
	guint32 codec;
	guint64 field;
	gboolean more;
	guint channels;
	guint rate;
	guint rate_index;
	guint32 crc;
	gboolean have_crc;

	g_return_val_if_fail(data != NULL || length == 0, NULL);

	if (length < 0x1c || memcmp(data, "FSB5", 4) != 0)
		return NULL;
	lf_unity_reader_init(&r, data, length, FALSE);
	(void)lf_unity_reader_skip(&r, 4);
	version = lf_unity_reader_u32(&r);
	(void)lf_unity_reader_u32(&r);           /* samples */
	header_size = lf_unity_reader_u32(&r);
	(void)lf_unity_reader_u32(&r);           /* names */
	(void)lf_unity_reader_u32(&r);           /* data */
	codec = lf_unity_reader_u32(&r);
	if (r.failed || version > 1 || codec != LF_FSB5_VORBIS || header_size < 8)
		return NULL;
	(void)lf_unity_reader_seek(&r, version == 1 ? 0x3c : 0x40);
	field = lf_unity_reader_u64(&r);
	more = (field & 1) != 0;
	rate_index = (guint)((field >> 1) & 0xf);
	rate = rate_index < G_N_ELEMENTS(rates) ? rates[rate_index] : 44100;
	channels = channel_codes[(field >> 5) & 3];
	crc = 0;
	have_crc = FALSE;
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
		else if (type == 11 && size >= 4) {
			crc = lf_unity_reader_u32(&r);
			have_crc = !r.failed;
		}
		(void)lf_unity_reader_seek(&r, at);
		(void)lf_unity_reader_skip(&r, size);
	}
	if (!have_crc)
		return NULL;
	{
		g_autofree gchar *name = g_strdup_printf("setup_%08x.bin", crc);
		gchar *path = g_build_filename(lf_fsb5_get_vorbis_setup_dir(), name, NULL);
		g_autoptr(GError) local = NULL;

		/* a header not there yet is rebuilt with libvorbis when it can be */
		if (lf_vorbis_setup_can_regenerate() && !lf_vorbis_setup_ensure(path, crc, channels, rate, &local))
			g_debug("Vorbis setup %08x: %s", crc, local->message);
		return path;
	}
}

/* the Ogg page checksum: CRC-32 polynomial 0x04c11db7, unreflected, 0 in */
static guint32
ogg_crc(
	const guint8 *data,
	gsize         length
){
	guint32 crc;
	gsize i;

	crc = 0;
	for (i = 0; i < length; i++) {
		guint k;

		crc ^= (guint32)data[i] << 24;
		for (k = 0; k < 8; k++)
			crc = (crc & 0x80000000u) ? (crc << 1) ^ 0x04c11db7u : crc << 1;
	}
	return crc;
}

/* appends one Ogg page holding exactly one packet */
static void
ogg_page(
	GByteArray   *out,
	const guint8 *packet,
	gsize         size,
	guint8        flags,
	guint64       granule,
	guint32       sequence
){
	guint8 header[27];
	guint8 lacing[255];
	gsize at;
	guint segments;
	guint32 crc;
	guint k;

	/* lacing: 255s and the remainder (0 after an exact multiple) */
	segments = (guint)(size / 255) + 1;
	for (k = 0; k + 1 < segments; k++)
		lacing[k] = 255;
	lacing[segments - 1] = (guint8)(size % 255);
	memcpy(header, "OggS", 4);
	header[4] = 0;
	header[5] = flags;
	for (k = 0; k < 8; k++)
		header[6 + k] = (guint8)(granule >> (8 * k));
	header[14] = 0x47; header[15] = 0x46; header[16] = 0x53; header[17] = 0x42;  /* serial "GFSB" */
	for (k = 0; k < 4; k++)
		header[18 + k] = (guint8)(sequence >> (8 * k));
	memset(header + 22, 0, 4);
	header[26] = (guint8)segments;
	at = out->len;
	g_byte_array_append(out, header, 27);
	g_byte_array_append(out, lacing, segments);
	g_byte_array_append(out, packet, (guint)size);
	crc = ogg_crc(out->data + at, out->len - at);
	for (k = 0; k < 4; k++)
		out->data[at + 22 + k] = (guint8)(crc >> (8 * k));
}

GBytes *
lf_fsb5_vorbis_to_ogg(
	const guint8  *packets,
	gsize          length,
	guint          channels,
	guint          rate,
	guint64        frames,
	GBytes        *setup,
	GError       **error
){
	static const gchar vendor[] = "librefall FSB5 rebuild";
	g_autoptr(GByteArray) out = NULL;
	g_autoptr(GByteArray) setup_packet = NULL;
	guint8 id[30];
	guint8 comment[7 + 4 + sizeof(vendor) - 1 + 4 + 1];
	const guint8 *s;
	gsize s_len;
	gsize at;
	guint32 sequence;
	guint64 granule;
	guint k;

	g_return_val_if_fail(packets != NULL || length == 0, NULL);
	g_return_val_if_fail(setup != NULL, NULL);

	s = (const guint8 *)g_bytes_get_data(setup, &s_len);
	setup_packet = g_byte_array_new();
	if (s_len >= 6 && memcmp(s, "vorbis", 6) == 0) {
		guint8 type = 5;

		g_byte_array_append(setup_packet, &type, 1);
	}
	g_byte_array_append(setup_packet, s, (guint)s_len);
	if (setup_packet->len < 7 + 4 || setup_packet->data[0] != 5 ||
	    memcmp(setup_packet->data + 1, "vorbis", 6) != 0 || channels == 0 || channels > 255 ||
	    rate == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "Vorbis setup header of %" G_GSIZE_FORMAT " bytes is not one (%u channels, %u Hz)",
		            s_len, channels, rate);
		return NULL;
	}

	/* the identification header (Vorbis I, 4.2.2) */
	id[0] = 1;
	memcpy(id + 1, "vorbis", 6);
	memset(id + 7, 0, 4);                       /* version 0 */
	id[11] = (guint8)channels;
	for (k = 0; k < 4; k++)
		id[12 + k] = (guint8)(rate >> (8 * k));
	memset(id + 16, 0, 12);                     /* bitrates unset */
	id[28] = (11 << 4) | 8;                     /* blocks of 2^8 and 2^11 */
	id[29] = 1;                                 /* framing */
	/* the comment header: a vendor, no comments */
	comment[0] = 3;
	memcpy(comment + 1, "vorbis", 6);
	for (k = 0; k < 4; k++)
		comment[7 + k] = (guint8)((sizeof(vendor) - 1) >> (8 * k));
	memcpy(comment + 11, vendor, sizeof(vendor) - 1);
	memset(comment + 11 + sizeof(vendor) - 1, 0, 4);
	comment[sizeof(comment) - 1] = 1;

	out = g_byte_array_new();
	sequence = 0;
	ogg_page(out, id, sizeof(id), 0x02, 0, sequence++);
	ogg_page(out, comment, sizeof(comment), 0, 0, sequence++);
	ogg_page(out, setup_packet->data, setup_packet->len, 0, 0, sequence++);

	/* the audio packets, one a page; the granule positions are an
	 * estimate (a long block's half each) except the last page's, which is
	 * the sample's frame count, so the decoder trims the end exactly */
	at = 0;
	granule = 0;
	while (at + 2 <= length) {
		gsize size;
		gboolean last;

		size = (gsize)packets[at] | ((gsize)packets[at + 1] << 8);
		if (size == 0)
			break;
		if (at + 2 + size > length) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "FSB5 Vorbis packet of %" G_GSIZE_FORMAT " bytes at %" G_GSIZE_FORMAT
			            " runs past the sample's %" G_GSIZE_FORMAT, size, at, length);
			return NULL;
		}
		last = at + 2 + size + 2 > length ||
		       (packets[at + 2 + size] | (packets[at + 2 + size + 1] << 8)) == 0;
		granule = last ? frames : MIN(granule + 1024, frames);
		ogg_page(out, packets + at + 2, size, last ? 0x04 : 0, granule, sequence++);
		at += 2 + size;
	}
	if (sequence == 3) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "FSB5 Vorbis sample has no packets");
		return NULL;
	}
	return g_byte_array_free_to_bytes((GByteArray *)g_steal_pointer(&out));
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
	guint32 vorbis_crc;
	gboolean has_vorbis;
	guint64 frames;

	dsp_coefs = NULL;
	vorbis_crc = 0;
	has_vorbis = FALSE;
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
	frames = field >> 34;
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
		else if (type == 11 && size >= 4) {
			vorbis_crc = lf_unity_reader_u32(&r);   /* VORBISDATA: the setup's CRC-32 */
			has_vorbis = !r.failed;
		}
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
	case LF_FSB5_VORBIS: {
		g_autofree gchar *name = NULL;
		g_autofree gchar *path = NULL;
		g_autoptr(GBytes) setup = NULL;
		g_autoptr(GBytes) ogg = NULL;
		gchar *contents;
		gsize size;
		GBytes *wav;

		if (!has_vorbis) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "Vorbis AudioClip without its VORBISDATA chunk");
			return NULL;
		}
		/* the setup header FMOD named by its CRC-32 */
		name = g_strdup_printf("setup_%08x.bin", vorbis_crc);
		path = g_build_filename(lf_fsb5_get_vorbis_setup_dir(), name, NULL);
		/* not there yet: rebuilt with libvorbis when this build can */
		if (lf_vorbis_setup_can_regenerate()) {
			g_autoptr(GError) local = NULL;

			if (!lf_vorbis_setup_ensure(path, vorbis_crc, channels, rate, &local))
				g_debug("Vorbis setup %08x: %s", vorbis_crc, local->message);
		}
		if (!g_file_get_contents(path, &contents, &size, NULL)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "Vorbis AudioClip: FMOD strips the Vorbis setup header and keeps its "
			            "CRC-32; %s (a libvorbis setup header) is not there, so the clip "
			            "cannot be rebuilt (docs/formats/dfmod.org, \"FSB5 Vorbis\")", path);
			return NULL;
		}
		setup = g_bytes_new_take(contents, size);
		{
			const guint8 *b = (const guint8 *)g_bytes_get_data(setup, NULL);
			g_autoptr(GByteArray) typed = g_byte_array_new();
			guint8 five = 5;
			guint32 crc;

			/* the CRC of the packet as stored, or of it with its type
			 * byte when the file starts at "vorbis" */
			crc = lf_crc32(b, size);
			if (crc != vorbis_crc && size > 0 && b[0] == 'v') {
				g_byte_array_append(typed, &five, 1);
				g_byte_array_append(typed, b, (guint)size);
				crc = lf_crc32(typed->data, typed->len);
			}
			if (crc != vorbis_crc) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "%s has CRC-32 %08x, not %08x", path, crc, vorbis_crc);
				return NULL;
			}
		}
		ogg = lf_fsb5_vorbis_to_ogg(data + data_start + offset, (gsize)(end - offset), channels,
		                            rate, frames, setup, error);
		if (ogg == NULL)
			return NULL;
		wav = lf_ogg_vorbis_to_wav(ogg, error);
		if (wav == NULL)
			return NULL;
		if (out_extension != NULL)
			*out_extension = "wav";
		return wav;
	}
	default:
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "AudioClip codec %s (%u) is not extracted", lf_fsb5_codec_name(codec), codec);
		return NULL;
	}
}
