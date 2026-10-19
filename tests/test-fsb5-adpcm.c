/*
 * test-fsb5-adpcm.c - FSB5 ADPCM AudioClips: GC ADPCM, IMA, VAG, HEVAG (gaps G8)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: banks written here (one sample, an optional dspcoeff chunk)
 * with codes whose decoded values follow from the codec arithmetic by
 * hand: a zero-coefficient GC ADPCM frame decodes to nibble times scale,
 * an IMA block starts with its header sample, a VAG frame with the zero
 * filter decodes to nibble << 12 >> shift.
 */

#include <librefall.h>
#include <libregnum.h>

#include <string.h>

#include "formats/lf-unity-private.h"

static void
put(
	GByteArray *b,
	guint64     v,
	guint       n
){
	guint i;

	for (i = 0; i < n; i++)
		g_byte_array_append(b, &(guint8){ (guint8)((v >> (8 * i)) & 0xff) }, 1);
}

/* a one-sample FSB5 bank; @coefs (32 bytes per channel) become a dspcoeff chunk */
static GBytes *
make_bank(
	guint32        codec,
	guint          channels,
	const guint8  *coefs,
	const guint8  *data,
	gsize          length
){
	GByteArray *b;
	guint64 field;
	guint chunk_size;
	guint i;

	chunk_size = coefs != NULL ? 32 * channels : 0;
	b = g_byte_array_new();
	g_byte_array_append(b, (const guint8 *)"FSB5", 4);
	put(b, 1, 4);
	put(b, 1, 4);
	put(b, 8 + (coefs != NULL ? 4 + chunk_size : 0), 4);
	put(b, 0, 4);
	put(b, length, 4);
	put(b, codec, 4);
	for (i = 0; i < 32; i++)
		put(b, 0, 1);
	/* rate index 8 = 44100 Hz; channel code 0 mono, 1 stereo */
	field = (coefs != NULL ? 1u : 0u) | (8u << 1) | ((guint64)(channels == 2 ? 1 : 0) << 5) |
	        ((guint64)(length / 2) << 34);
	put(b, field, 8);
	if (coefs != NULL) {
		put(b, ((guint64)6 << 25) | ((guint64)chunk_size << 1), 4);
		g_byte_array_append(b, coefs, chunk_size);
	}
	g_byte_array_append(b, data, (guint)length);
	return g_byte_array_free_to_bytes(b);
}

/* the decoded samples of the WAV a bank extracts to */
static gint16 *
extract(
	GBytes *bank,
	gsize  *count,
	guint  *rate,
	guint  *channels
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) wav = NULL;
	const gchar *ext = NULL;
	const guint8 *b;
	gint16 *samples;
	gsize size;
	gsize i;

	wav = lf_fsb5_extract(g_bytes_get_data(bank, NULL), g_bytes_get_size(bank), &ext, NULL, &error);
	g_assert_no_error(error);
	g_assert_nonnull(wav);
	g_assert_cmpstr(ext, ==, "wav");
	b = g_bytes_get_data(wav, &size);
	g_assert_cmpint(memcmp(b, "RIFF", 4), ==, 0);
	*channels = (guint)b[22];
	*rate = (guint)b[24] | (guint)b[25] << 8 | (guint)b[26] << 16;
	g_assert_cmpuint((guint)b[34], ==, 16);
	*count = (size - 44) / 2;
	samples = g_new(gint16, *count);
	for (i = 0; i < *count; i++)
		samples[i] = (gint16)((guint16)b[44 + 2 * i] | (guint16)b[45 + 2 * i] << 8);
	return samples;
}

static void
test_gcadpcm(void)
{
	guint8 coefs[32];
	guint8 frame[16];
	g_autoptr(GBytes) bank = NULL;
	g_autofree gint16 *s = NULL;
	gsize count;
	guint rate;
	guint channels;
	guint i;

	/* coefficient pair 0 = (0, 0): a sample is nibble x 2^scale */
	memset(coefs, 0, sizeof coefs);
	memset(frame, 0, sizeof frame);
	frame[0] = 0x01;                     /* pair 0, scale 2^1 */
	for (i = 0; i < 7; i++)
		frame[1 + i] = (guint8)(((2 * i) & 7) << 4 | ((2 * i + 1) & 7));   /* nibbles 0 .. 7 */
	/* a second frame with a negative nibble (0xf = -1) at scale 2^3 */
	frame[8] = 0x03;
	frame[9] = 0xf0;
	bank = make_bank(LF_FSB5_GCADPCM, 1, coefs, frame, 16);
	s = extract(bank, &count, &rate, &channels);
	g_assert_cmpuint(count, ==, 28);
	g_assert_cmpuint(rate, ==, 44100);
	g_assert_cmpuint(channels, ==, 1);
	for (i = 0; i < 14; i++)
		g_assert_cmpint(s[i], ==, (gint)(i % 8) * 2);
	g_assert_cmpint(s[14], ==, -8);
	g_assert_cmpint(s[15], ==, 0);
}

static void
test_gcadpcm_history(void)
{
	guint8 coefs[32];
	guint8 frame[8];
	g_autoptr(GBytes) bank = NULL;
	g_autofree gint16 *s = NULL;
	gsize count;
	guint rate;
	guint channels;

	/* pair 0 = (2048, 0), i.e. 1.0 x the previous sample: a constant walks on */
	memset(coefs, 0, sizeof coefs);
	coefs[0] = 0x08;
	coefs[1] = 0x00;
	memset(frame, 0, sizeof frame);
	frame[0] = 0x00;                     /* scale 2^0 */
	frame[1] = 0x50;                     /* +5, then 0 */
	bank = make_bank(LF_FSB5_GCADPCM, 1, coefs, frame, 8);
	s = extract(bank, &count, &rate, &channels);
	g_assert_cmpint(s[0], ==, 5);
	g_assert_cmpint(s[1], ==, 5);
	g_assert_cmpint(s[2], ==, 5);

	/* without the coefficient chunk the bank is refused */
	{
		g_autoptr(GBytes) bare = make_bank(LF_FSB5_GCADPCM, 1, NULL, frame, 8);
		g_autoptr(GError) error = NULL;

		g_assert_null(lf_fsb5_extract(g_bytes_get_data(bare, NULL), g_bytes_get_size(bare),
		                              NULL, NULL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

static void
test_ima(void)
{
	guint8 block[36];
	g_autoptr(GBytes) bank = NULL;
	g_autofree gint16 *s = NULL;
	gsize count;
	guint rate;
	guint channels;

	/* predictor 100, step index 0 (step 7): codes 4 (+7, index 2), 12 (-(9 +4 +2... see below) */
	memset(block, 0, sizeof block);
	block[0] = 100;
	block[1] = 0;
	block[2] = 0;
	block[4] = 0x04;                     /* codes 4 then 0 */
	bank = make_bank(LF_FSB5_IMAADPCM, 1, NULL, block, 36);
	s = extract(bank, &count, &rate, &channels);
	g_assert_cmpuint(count, ==, 65);
	g_assert_cmpint(s[0], ==, 100);
	/* code 4: diff = 7 >> 3 (0) + 7 = 7 */
	g_assert_cmpint(s[1], ==, 107);
	/* index 0 + 2 = 2 (step 9); code 0: diff = 9 >> 3 = 1 */
	g_assert_cmpint(s[2], ==, 108);
}

static void
test_vag(void)
{
	guint8 frame[16];
	g_autoptr(GBytes) bank = NULL;
	g_autofree gint16 *s = NULL;
	gsize count;
	guint rate;
	guint channels;

	/* predictor 0 (no filter), shift 12: a nibble n decodes to n << 12 >> 12 = n */
	memset(frame, 0, sizeof frame);
	frame[0] = 0x0c;
	frame[2] = 0x21;                     /* low nibble first: 1, 2 */
	frame[3] = 0xf3;                     /* 3, -1 */
	bank = make_bank(LF_FSB5_VAG, 1, NULL, frame, 16);
	s = extract(bank, &count, &rate, &channels);
	g_assert_cmpuint(count, ==, 28);
	g_assert_cmpint(s[0], ==, 1);
	g_assert_cmpint(s[1], ==, 2);
	g_assert_cmpint(s[2], ==, 3);
	g_assert_cmpint(s[3], ==, -1);

	/* the filter 1 history: 60/64 of the last sample is added */
	frame[0] = 0x1c;
	frame[2] = 0x40;                     /* 0 then 4 */
	frame[3] = 0x00;
	g_clear_pointer(&bank, g_bytes_unref);
	g_clear_pointer(&s, g_free);
	bank = make_bank(LF_FSB5_HEVAG, 1, NULL, frame, 16);
	s = extract(bank, &count, &rate, &channels);
	g_assert_cmpint(s[0], ==, 0);
	g_assert_cmpint(s[1], ==, 4);
	/* 4 * 60 + 32 >> 6 = 4 (history x filter) */
	g_assert_cmpint(s[2], ==, 4);
}

static void
test_stereo_interleave(void)
{
	guint8 coefs[64];
	guint8 frames[16];
	g_autoptr(GBytes) bank = NULL;
	g_autofree gint16 *s = NULL;
	gsize count;
	guint rate;
	guint channels;

	/* two GC ADPCM channels, one frame each: left 1,1,... right 2,2,... */
	memset(coefs, 0, sizeof coefs);
	memset(frames, 0, sizeof frames);
	frames[0] = 0x00;
	frames[1] = 0x11;
	frames[8] = 0x00;
	frames[9] = 0x22;
	bank = make_bank(LF_FSB5_GCADPCM, 2, coefs, frames, 16);
	s = extract(bank, &count, &rate, &channels);
	g_assert_cmpuint(channels, ==, 2);
	g_assert_cmpuint(count, ==, 28);
	g_assert_cmpint(s[0], ==, 1);
	g_assert_cmpint(s[1], ==, 2);
	g_assert_cmpint(s[2], ==, 1);
	g_assert_cmpint(s[3], ==, 2);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/fsb5-adpcm/gcadpcm", test_gcadpcm);
	g_test_add_func("/fsb5-adpcm/gcadpcm/history", test_gcadpcm_history);
	g_test_add_func("/fsb5-adpcm/ima", test_ima);
	g_test_add_func("/fsb5-adpcm/vag", test_vag);
	g_test_add_func("/fsb5-adpcm/stereo", test_stereo_interleave);
	return g_test_run();
}
