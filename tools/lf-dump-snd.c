/*
 * lf-dump-snd.c - lf-dump snd: DAGGER.SND clips
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.8 (audio).  Lists the clips of DAGGER.SND (a file, or an ARENA2
 * directory holding it in any case) with their record ids, sizes,
 * lengths and Daggerfall Unity SoundClips names; --record N details one;
 * --out DIR writes WAV files (one with --record, every non-empty clip
 * without).  The usage line is in LF_DUMP_COMMANDS (lf-dump.h).
 */

#include "lf-dump.h"

#include <errno.h>
#include <glib/gstdio.h>

/* PATH is DAGGER.SND itself or a directory containing it */
static LfSndFile *
open_snd(
	const gchar  *path,
	GError      **error
){
	g_autoptr(LfVfs) vfs = NULL;
	g_autofree gchar *file = NULL;

	if (!g_file_test(path, G_FILE_TEST_IS_DIR))
		return lf_snd_file_new_from_file(path, error);

	vfs = lf_vfs_new(path);
	file = lf_vfs_find_arena2(vfs, "DAGGER.SND");
	if (file == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no DAGGER.SND in %s", path);
		return NULL;
	}
	return lf_snd_file_new_from_file(file, error);
}

/* one clip as <out>/<index>.wav */
static gboolean
export_clip(
	LfSndFile    *snd,
	guint         index,
	const gchar  *out,
	GError      **error
){
	g_autoptr(GBytes) wav = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *file = NULL;
	gconstpointer data;
	gsize size;

	wav = lf_snd_file_get_wav(snd, index, error);
	if (wav == NULL)
		return FALSE;

	name = g_strdup_printf("%u.wav", index);
	file = g_build_filename(out, name, NULL);
	data = g_bytes_get_data(wav, &size);
	if (!g_file_set_contents(file, (const gchar *)data, (gssize)size, error))
		return FALSE;
	g_print("wrote %s\n", file);
	return TRUE;
}

static void
print_clip(
	LfSndFile *snd,
	guint      index
){
	g_autoptr(GBytes) wav = NULL;
	const gchar *name;
	gsize samples;

	wav = lf_snd_file_get_wav(snd, index, NULL);
	samples = wav != NULL ? g_bytes_get_size(wav) - LF_SND_WAV_HEADER_SIZE : 0;
	name = lf_sound_clip_get_name((gint)index);
	g_print("%6u  %8u %10" G_GSIZE_FORMAT " %8.3f  %s\n", index,
	        lf_snd_file_get_record_id(snd, index), samples,
	        wav != NULL ? lf_sound_wav_get_duration(wav) : 0.0,
	        name != NULL ? name : "-");
}

gint
lf_dump_cmd_snd(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfSndFile) snd = NULL;
	g_autoptr(GError) error = NULL;
	guint count;
	guint i;

	snd = open_snd(path, &error);
	if (snd == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	count = lf_snd_file_get_count(snd);

	if (opts->record >= 0 && (guint)opts->record >= count) {
		g_printerr("lf-dump: DAGGER.SND has %u clips, no clip %d\n", count, opts->record);
		return LF_DUMP_EXIT_ERROR;
	}
	if (opts->out != NULL && g_mkdir_with_parents(opts->out, 0755) != 0) {
		g_printerr("lf-dump: cannot create %s: %s\n", opts->out, g_strerror(errno));
		return LF_DUMP_EXIT_ERROR;
	}

	g_print("DAGGER.SND: %u clips, %u Hz 8-bit mono\n", count, (guint)LF_SND_SAMPLE_RATE);
	g_print("%6s  %8s %10s %8s  %s\n", "clip", "id", "bytes", "seconds", "name");

	for (i = 0; i < count; i++) {
		if (opts->record >= 0 && i != (guint)opts->record)
			continue;
		print_clip(snd, i);

		/* --out: the chosen clip, or every clip that has samples */
		if (opts->out != NULL &&
		    (opts->record >= 0 || lf_bsa_file_get_record_size(lf_snd_file_get_bsa_file(snd), i) > 0)) {
			if (!export_clip(snd, i, opts->out, &error)) {
				g_printerr("lf-dump: clip %u: %s\n", i, error->message);
				return LF_DUMP_EXIT_ERROR;
			}
		}
	}
	return LF_DUMP_EXIT_OK;
}
