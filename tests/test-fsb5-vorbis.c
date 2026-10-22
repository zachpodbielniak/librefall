/*
 * test-fsb5-vorbis.c - FSB5 Vorbis AudioClips rebuilt with a setup header (gaps G8)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: tests/fixtures/audio/fsb5-vorbis-setup.bin and
 * fsb5-vorbis-packets.bin are a quarter second of a 440 Hz sine at
 * 44.1 kHz, mono, encoded by us with libvorbis (ffmpeg -c:a libvorbis
 * -q:a 0) and split as FMOD stores it: the setup header alone, the audio
 * packets each behind a little-endian u16 size.  A bank names the setup by
 * its CRC-32; with the header in the setup directory the clip becomes a
 * WAV of the bank's 11 025 frames whose tone is 440 Hz; without it, the
 * error names the file; a header with another CRC, a bank without its
 * VORBISDATA chunk and a cut packet are refused.  With libvorbis
 * (libvorbis-devel) the stripped header is rebuilt by searching the
 * encoder's qualities for its CRC, so an empty directory is enough.
 */

#include <librefall.h>

#include <glib/gstdio.h>
#include <math.h>
#include <string.h>


#include "formats/lf-unity-private.h"

#define FRAMES (11025)

static GBytes *
fixture(const gchar *name)
{
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;
	gchar *contents;
	gsize size;

	path = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "audio", name, NULL);
	g_assert_true(g_file_get_contents(path, &contents, &size, &error));
	g_assert_no_error(error);
	return g_bytes_new_take(contents, size);
}

static void
put(
	GByteArray *b,
	guint64     v,
	guint       n
){
	guint i;

	for (i = 0; i < n; i++) {
		guint8 byte = (guint8)((v >> (8 * i)) & 0xff);

		g_byte_array_append(b, &byte, 1);
	}
}

/* a one-sample Vorbis bank at 44.1 kHz mono: @crc in a VORBISDATA chunk
 * (none when @with_chunk is FALSE), @data the packets */
static GBytes *
make_bank(
	guint32       crc,
	gboolean      with_chunk,
	const guint8 *data,
	gsize         length
){
	GByteArray *b;
	guint64 field;
	guint i;

	b = g_byte_array_new();
	g_byte_array_append(b, (const guint8 *)"FSB5", 4);
	put(b, 1, 4);
	put(b, 1, 4);
	put(b, 8 + (with_chunk ? 4 + 4 : 0), 4);
	put(b, 0, 4);
	put(b, length, 4);
	put(b, LF_FSB5_VORBIS, 4);
	for (i = 0; i < 32; i++)
		put(b, 0, 1);
	field = (with_chunk ? 1u : 0u) | (8u << 1) | ((guint64)FRAMES << 34);
	put(b, field, 8);
	if (with_chunk) {
		put(b, ((guint64)11 << 25) | ((guint64)4 << 1), 4);
		put(b, crc, 4);
	}
	g_byte_array_append(b, data, (guint)length);
	return g_byte_array_free_to_bytes(b);
}

/* the setup directory, a fresh one with @setup in it (NULL: empty) */
static gchar *
setup_dir(GBytes *setup)
{
	gchar *dir;

	dir = g_dir_make_tmp("lf-vorbis-setups-XXXXXX", NULL);
	g_assert_nonnull(dir);
	if (setup != NULL) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *path = NULL;

		name = g_strdup_printf("setup_%08x.bin",
		                       lf_crc32(g_bytes_get_data(setup, NULL), g_bytes_get_size(setup)));
		path = g_build_filename(dir, name, NULL);
		g_assert_true(g_file_set_contents(path, g_bytes_get_data(setup, NULL),
		                                  (gssize)g_bytes_get_size(setup), NULL));
	}
	lf_fsb5_set_vorbis_setup_dir(dir);
	return dir;
}

static void
remove_dir(gchar *dir)
{
	g_autoptr(GDir) d = g_dir_open(dir, 0, NULL);
	const gchar *name;

	while (d != NULL && (name = g_dir_read_name(d)) != NULL) {
		g_autofree gchar *path = g_build_filename(dir, name, NULL);

		g_remove(path);
	}
	g_rmdir(dir);
	g_free(dir);
	lf_fsb5_set_vorbis_setup_dir(NULL);
}

static void
test_crc32(void)
{
	/* the check value of CRC-32/ISO-HDLC */
	g_assert_cmphex(lf_crc32((const guint8 *)"123456789", 9), ==, 0xcbf43926u);
	g_assert_cmphex(lf_crc32(NULL, 0), ==, 0u);
}

static void
test_rebuilt(void)
{
	g_autoptr(GBytes) setup = fixture("fsb5-vorbis-setup.bin");
	g_autoptr(GBytes) packets = fixture("fsb5-vorbis-packets.bin");
	g_autoptr(GBytes) bank = NULL;
	g_autoptr(GBytes) wav = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *ext = NULL;
	const guint8 *w;
	gchar *dir;
	gsize size;
	guint32 data_size;
	guint crossings;
	gsize i;

	dir = setup_dir(setup);
	bank = make_bank(lf_crc32(g_bytes_get_data(setup, NULL), g_bytes_get_size(setup)), TRUE,
	                 g_bytes_get_data(packets, NULL), g_bytes_get_size(packets));
	wav = lf_fsb5_extract(g_bytes_get_data(bank, NULL), g_bytes_get_size(bank), &ext, NULL, &error);
	g_assert_no_error(error);
	g_assert_nonnull(wav);
	g_assert_cmpstr(ext, ==, "wav");

	/* a 16-bit mono PCM WAV at 44.1 kHz, the bank's frames */
	w = (const guint8 *)g_bytes_get_data(wav, &size);
	g_assert_cmpuint(size, >, 44);
	g_assert_cmpint(memcmp(w, "RIFF", 4), ==, 0);
	g_assert_cmpuint((guint)(w[22] | (w[23] << 8)), ==, 1);
	g_assert_cmpuint((guint32)(w[24] | (w[25] << 8) | (w[26] << 16) | ((guint32)w[27] << 24)), ==, 44100);
	data_size = (guint32)(w[40] | (w[41] << 8) | (w[42] << 16) | ((guint32)w[43] << 24));
	g_assert_cmpuint(data_size / 2, ==, FRAMES);

	/* 440 Hz: about 2 x 440 x 0.25 sign changes */
	crossings = 0;
	for (i = 1; i < data_size / 2; i++) {
		gint16 a = (gint16)(w[44 + (i - 1) * 2] | (w[45 + (i - 1) * 2] << 8));
		gint16 b = (gint16)(w[44 + i * 2] | (w[45 + i * 2] << 8));

		if ((a < 0) != (b < 0))
			crossings++;
	}
	g_assert_cmpuint(crossings, >, 200);
	g_assert_cmpuint(crossings, <, 240);
	remove_dir(dir);
}

static void
test_missing_and_wrong(void)
{
	g_autoptr(GBytes) setup = fixture("fsb5-vorbis-setup.bin");
	g_autoptr(GBytes) packets = fixture("fsb5-vorbis-packets.bin");
	g_autoptr(GBytes) bank = NULL;
	g_autoptr(GBytes) bare = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *wrong = NULL;
	guint32 crc;
	gchar *dir;

	/* a CRC no libvorbis quality gives (the fixture's, one bit off), so
	 * a build with libvorbis cannot rebuild it either */
	crc = lf_crc32(g_bytes_get_data(setup, NULL), g_bytes_get_size(setup)) ^ 1u;
	bank = make_bank(crc, TRUE, g_bytes_get_data(packets, NULL), g_bytes_get_size(packets));

	/* no header in the directory: the error names the file */
	dir = setup_dir(NULL);
	g_assert_null(lf_fsb5_extract(g_bytes_get_data(bank, NULL), g_bytes_get_size(bank), NULL, NULL,
	                              &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	wrong = g_strdup_printf("setup_%08x.bin", crc);
	g_assert_nonnull(strstr(error->message, wrong));
	g_clear_error(&error);

	/* a file of that name whose contents have another CRC */
	{
		g_autofree gchar *path = g_build_filename(dir, wrong, NULL);

		g_assert_true(g_file_set_contents(path, "\005vorbis-not-a-setup", -1, NULL));
	}
	g_assert_null(lf_fsb5_extract(g_bytes_get_data(bank, NULL), g_bytes_get_size(bank), NULL, NULL,
	                              &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	remove_dir(dir);

	/* no VORBISDATA chunk */
	bare = make_bank(0, FALSE, g_bytes_get_data(packets, NULL), g_bytes_get_size(packets));
	g_assert_null(lf_fsb5_extract(g_bytes_get_data(bare, NULL), g_bytes_get_size(bare), NULL, NULL,
	                              &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* the header FMOD stripped is rebuilt with libvorbis: the fixture was
 * encoded at quality 0, mono, 44.1 kHz, so an empty setup directory is
 * enough; the rebuilt header is kept there for the next start */
static void
test_regenerated(void)
{
	g_autoptr(GBytes) setup = fixture("fsb5-vorbis-setup.bin");
	g_autoptr(GBytes) packets = fixture("fsb5-vorbis-packets.bin");
	g_autoptr(GBytes) bank = NULL;
	g_autoptr(GBytes) wav = NULL;
	g_autoptr(GBytes) again = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *listed = NULL;
	guint32 crc;
	gchar *dir;

	if (!lf_vorbis_setup_can_regenerate()) {
		g_assert_null(lf_vorbis_setup_regenerate(1u, 1, 44100, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		g_test_skip("this build has no libvorbis (libvorbis-devel)");
		return;
	}
	crc = lf_crc32(g_bytes_get_data(setup, NULL), g_bytes_get_size(setup));
	again = lf_vorbis_setup_regenerate(crc, 1, 44100, &error);
	g_assert_no_error(error);
	g_assert_nonnull(again);
	g_assert_true(g_bytes_equal(again, setup));

	/* the bank's sample lookup rebuilds it into the directory ... */
	bank = make_bank(crc, TRUE, g_bytes_get_data(packets, NULL), g_bytes_get_size(packets));
	dir = setup_dir(NULL);
	listed = lf_fsb5_vorbis_setup_path(g_bytes_get_data(bank, NULL), g_bytes_get_size(bank));
	g_assert_nonnull(listed);
	g_assert_true(g_str_has_prefix(listed, dir));
	g_assert_true(g_file_test(listed, G_FILE_TEST_IS_REGULAR));
	/* ... and the clip is rebuilt as a WAV of all its frames */
	wav = lf_fsb5_extract(g_bytes_get_data(bank, NULL), g_bytes_get_size(bank), NULL, NULL, &error);
	g_assert_no_error(error);
	g_assert_nonnull(wav);
	remove_dir(dir);

	/* bad arguments are refused, not searched */
	g_assert_null(lf_vorbis_setup_regenerate(crc, 0, 44100, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_rebuild_errors(void)
{
	g_autoptr(GBytes) setup = fixture("fsb5-vorbis-setup.bin");
	g_autoptr(GBytes) packets = fixture("fsb5-vorbis-packets.bin");
	g_autoptr(GBytes) junk = g_bytes_new_static("nonsense", 8);
	g_autoptr(GBytes) ogg = NULL;
	g_autoptr(GError) error = NULL;
	const guint8 *p;
	gsize n;

	p = (const guint8 *)g_bytes_get_data(packets, &n);
	/* a packet cut short */
	g_assert_null(lf_fsb5_vorbis_to_ogg(p, 10, 1, 44100, FRAMES, setup, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	/* not a setup header */
	g_assert_null(lf_fsb5_vorbis_to_ogg(p, n, 1, 44100, FRAMES, junk, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	/* no packets at all */
	g_assert_null(lf_fsb5_vorbis_to_ogg((const guint8 *)"\0\0", 2, 1, 44100, FRAMES, setup, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	/* the rebuilt stream probes as Ogg Vorbis at the bank's rate */
	ogg = lf_fsb5_vorbis_to_ogg(p, n, 1, 44100, FRAMES, setup, &error);
	g_assert_no_error(error);
	{
		guint rate = 0;
		guint channels = 0;

		g_assert_true(lf_ogg_vorbis_probe(ogg, &rate, &channels, NULL, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(rate, ==, 44100);
		g_assert_cmpuint(channels, ==, 1);
	}
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/fsb5-vorbis/crc32", test_crc32);
	g_test_add_func("/fsb5-vorbis/rebuilt", test_rebuilt);
	g_test_add_func("/fsb5-vorbis/missing-and-wrong", test_missing_and_wrong);
	g_test_add_func("/fsb5-vorbis/rebuild-errors", test_rebuild_errors);
	g_test_add_func("/fsb5-vorbis/regenerated", test_regenerated);
	return g_test_run();
}
