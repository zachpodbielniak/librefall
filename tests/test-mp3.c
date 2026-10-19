/*
 * test-mp3.c - MPEG audio clips: probing and decoding (gaps G8, U9.2 / U14.6)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the committed tests/fixtures/audio/tone.mp3 (half a second of a
 * 440 Hz tone, 22.05 kHz mono, made for these tests).  The probe reads the
 * rate, channels and length from the frame headers, skips an ID3v2 tag and
 * refuses junk; the decoder returns a 16-bit PCM WAV with the same rate that
 * carries the tone.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>

/* the committed MPEG fixture */
static GBytes *
tone_mp3(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	gchar *contents;
	gsize length;

	path = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "audio", "tone.mp3", NULL);
	g_assert_true(g_file_get_contents(path, &contents, &length, &error));
	g_assert_no_error(error);
	return g_bytes_new_take(contents, length);
}

static void
test_probe(void)
{
	g_autoptr(GBytes) mp3 = tone_mp3();
	g_autoptr(GError) error = NULL;
	guint rate;
	guint channels;
	gdouble duration;

	g_assert_true(lf_mp3_probe(mp3, &rate, &channels, &duration, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(rate, ==, 22050);
	g_assert_cmpuint(channels, ==, 1);
	/* a whole number of 576-sample frames around half a second */
	g_assert_cmpfloat(duration, >, 0.45);
	g_assert_cmpfloat(duration, <, 0.75);
}

static void
test_probe_id3(void)
{
	g_autoptr(GBytes) mp3 = tone_mp3();
	g_autoptr(GBytes) tagged = NULL;
	g_autoptr(GError) error = NULL;
	GByteArray *b;
	guint rate;
	guint channels;
	guint8 id3[10] = { 'I', 'D', '3', 3, 0, 0, 0, 0, 1, 0x05 };   /* 128 + 5 = 133 bytes of tag */
	guint8 pad[133];

	/* an ID3v2.3 tag in front: the frames start after its syncsafe size */
	memset(pad, 0, sizeof pad);
	b = g_byte_array_new();
	g_byte_array_append(b, id3, sizeof id3);
	g_byte_array_append(b, pad, sizeof pad);
	g_byte_array_append(b, g_bytes_get_data(mp3, NULL), (guint)g_bytes_get_size(mp3));
	tagged = g_byte_array_free_to_bytes(b);
	g_assert_true(lf_mp3_probe(tagged, &rate, &channels, NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(rate, ==, 22050);
	g_assert_cmpuint(channels, ==, 1);
}

static void
test_probe_bad(void)
{
	g_autoptr(GBytes) mp3 = tone_mp3();
	g_autoptr(GBytes) junk = g_bytes_new_static("this is not audio at all, not at all", 36);
	g_autoptr(GBytes) empty = g_bytes_new_static("", 0);
	g_autoptr(GBytes) cut = NULL;
	g_autoptr(GError) error = NULL;
	guint8 ff[64];

	g_assert_false(lf_mp3_probe(junk, NULL, NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_mp3_probe(empty, NULL, NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	/* sync bits but the reserved bitrate index 15: not a frame */
	memset(ff, 0xff, sizeof ff);
	{
		g_autoptr(GBytes) reserved = g_bytes_new(ff, sizeof ff);

		g_assert_false(lf_mp3_probe(reserved, NULL, NULL, NULL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
	/* a cut file still probes (a shorter length), and its to_wav is junk-free */
	cut = g_bytes_new_from_bytes(mp3, 0, g_bytes_get_size(mp3) / 2);
	g_assert_true(lf_mp3_probe(cut, NULL, NULL, NULL, &error));
	g_assert_no_error(error);
	g_assert_null(lf_mp3_to_wav(junk, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_decode(void)
{
	g_autoptr(GBytes) mp3 = tone_mp3();
	g_autoptr(GBytes) wav = NULL;
	g_autoptr(GError) error = NULL;
	const guint8 *b;
	gsize size;
	gsize i;
	gsize crossings;
	gint16 prev;
	gint peak;

	wav = lf_mp3_to_wav(mp3, &error);
	g_assert_no_error(error);
	g_assert_nonnull(wav);
	b = g_bytes_get_data(wav, &size);
	g_assert_cmpuint(size, >, 44 + 2000);
	g_assert_cmpint(memcmp(b, "RIFF", 4), ==, 0);
	g_assert_cmpint(memcmp(b + 8, "WAVEfmt ", 8), ==, 0);
	g_assert_cmpuint((guint)b[22], ==, 1);                                      /* mono */
	g_assert_cmpuint((guint)b[24] | (guint)b[25] << 8, ==, 22050);              /* rate */
	g_assert_cmpuint((guint)b[34], ==, 16);                                     /* bits */

	/* a 440 Hz tone crosses zero about 880 times a second: half a second ~ 440 */
	crossings = 0;
	peak = 0;
	prev = 0;
	for (i = 44; i + 1 < size; i += 2) {
		gint16 s;

		s = (gint16)((guint16)b[i] | (guint16)b[i + 1] << 8);
		if (i > 44 + 2000 && ((prev < 0 && s >= 0) || (prev >= 0 && s < 0)))
			crossings++;
		prev = s;
		peak = MAX(peak, abs(s));
	}
	g_assert_cmpint(peak, >, 3000);
	g_assert_cmpuint(crossings, >, 300);
	g_assert_cmpuint(crossings, <, 600);
}

static void
test_pcm_to_wav(void)
{
	g_autoptr(GBytes) wav = NULL;
	const gfloat samples[4] = { 0.0f, 1.0f, -1.0f, 2.0f };
	const guint8 *b;
	gsize size;

	wav = lf_pcm_to_wav(samples, 4, 8000, 2);
	b = g_bytes_get_data(wav, &size);
	g_assert_cmpuint(size, ==, 44 + 8);
	g_assert_cmpuint((guint)b[22], ==, 2);
	/* 1.0 is full scale, 2.0 clamps */
	g_assert_cmpint((gint16)((guint16)b[46] | (guint16)b[47] << 8), ==, 32767);
	g_assert_cmpint((gint16)((guint16)b[48] | (guint16)b[49] << 8), ==, -32767);
	g_assert_cmpint((gint16)((guint16)b[50] | (guint16)b[51] << 8), ==, 32767);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/mp3/probe", test_probe);
	g_test_add_func("/mp3/probe/id3", test_probe_id3);
	g_test_add_func("/mp3/probe/bad", test_probe_bad);
	g_test_add_func("/mp3/decode", test_decode);
	g_test_add_func("/mp3/pcm-to-wav", test_pcm_to_wav);
	return g_test_run();
}
