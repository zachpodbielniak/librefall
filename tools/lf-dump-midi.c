/*
 * lf-dump-midi.c - lf-dump: list MIDI.BSA songs, convert them to .mid
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS).  The file is MIDI.BSA or a single .HMI song.
 * Every song is converted with lf_hmi_file_to_smf() and the result
 * re-parsed with LfSmfInfo, so the listing doubles as a validation
 * pass.  --record N prints notes per channel and program for song N;
 * --out writes <song name>.mid files for listening.
 */

#include "lf-dump.h"

#include <string.h>

/* one row of the listing; details per channel/program when asked */
static gboolean
dump_song(
	LfHmiFile    *hmi,
	guint         index,
	const gchar  *record,
	const gchar  *song,
	gboolean      details,
	const gchar  *out
){
	g_autoptr(GBytes) smf = NULL;
	g_autoptr(LfSmfInfo) info = NULL;
	g_autoptr(GError) error = NULL;
	guint ch;

	smf = lf_hmi_file_to_smf(hmi);
	info = lf_smf_info_new_from_bytes(smf, &error);
	if (info == NULL) {
		g_printerr("lf-dump: %s: converted SMF is invalid: %s\n", record, error->message);
		return FALSE;
	}

	g_print("  %3u  %-14s %-16s %2u tracks %5u notes %7.1f s%s%s\n", index, record, song,
	        lf_hmi_file_get_track_count(hmi), lf_hmi_file_get_note_count(hmi),
	        lf_smf_info_get_duration(info),
	        lf_hmi_file_get_loop_start(hmi) >= 0 ? " loop" : "",
	        lf_smf_info_get_hanging_note_count(info) > 0 ? " HANGING-NOTES" : "");

	if (details) {
		for (ch = 0; ch < 16; ch++) {
			guint program;

			if (lf_smf_info_get_note_count(info, (gint)ch) == 0)
				continue;
			g_print("       channel %2u: %5u notes", ch + 1,
			        lf_smf_info_get_note_count(info, (gint)ch));
			for (program = 0; program < 128; program++) {
				guint n;

				n = lf_smf_info_get_program_note_count(info, ch, program);
				if (n > 0)
					g_print("  program %u: %u", program, n);
			}
			g_print("\n");
		}
	}

	if (out != NULL) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *file = NULL;
		gsize size;
		const gchar *data;

		name = g_strdup_printf("%s.mid", song);
		file = g_build_filename(out, name, NULL);
		data = (const gchar *)g_bytes_get_data(smf, &size);
		if (!g_file_set_contents(file, data, (gssize)size, &error)) {
			g_printerr("lf-dump: %s\n", error->message);
			return FALSE;
		}
	}
	return TRUE;
}

/* a lone .HMI: the song name is the lower-cased file stem */
static gint
dump_single(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfHmiFile) hmi = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *base = NULL;
	g_autofree gchar *song = NULL;
	gchar *dot;

	hmi = lf_hmi_file_new_from_file(path, &error);
	if (hmi == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	base = g_path_get_basename(path);
	song = g_ascii_strdown(base, -1);
	dot = strrchr(song, '.');
	if (dot != NULL)
		*dot = '\0';
	g_print("%s: HMI song, %u ticks per second\n", base, lf_hmi_file_get_ticks_per_second(hmi));
	if (opts->out != NULL && !lf_dump_prepare_out(opts->out))
		return LF_DUMP_EXIT_ERROR;
	return dump_song(hmi, 0, base, song, TRUE, opts->out) ? LF_DUMP_EXIT_OK : LF_DUMP_EXIT_ERROR;
}

static gboolean
is_hmi(const gchar *path)
{
	g_autoptr(GFile) file = NULL;
	g_autoptr(GFileInputStream) in = NULL;
	gchar magic[12];
	gsize got;

	file = g_file_new_for_path(path);
	in = g_file_read(file, NULL, NULL);
	if (in == NULL)
		return FALSE;
	if (!g_input_stream_read_all(G_INPUT_STREAM(in), magic, sizeof(magic), &got, NULL, NULL))
		return FALSE;
	return got == sizeof(magic) && memcmp(magic, "HMI-MIDISONG", sizeof(magic)) == 0;
}

gint
lf_dump_cmd_midi(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfMidiBsa) bsa = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *base = NULL;
	guint failures;
	guint i;

	if (is_hmi(path))
		return dump_single(opts, path);

	bsa = lf_midi_bsa_new_from_file(path, &error);
	if (bsa == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	if (opts->record >= 0 && (guint)opts->record >= lf_midi_bsa_get_count(bsa)) {
		g_printerr("lf-dump: no song %d\n", opts->record);
		return LF_DUMP_EXIT_ERROR;
	}
	if (opts->out != NULL && !lf_dump_prepare_out(opts->out))
		return LF_DUMP_EXIT_ERROR;

	base = g_path_get_basename(path);
	g_print("%s: %u songs\n", base, lf_midi_bsa_get_count(bsa));

	failures = 0;
	for (i = 0; i < lf_midi_bsa_get_count(bsa); i++) {
		g_autoptr(LfHmiFile) hmi = NULL;
		g_autoptr(GError) song_error = NULL;
		g_autofree gchar *song = NULL;

		if (opts->record >= 0 && (guint)opts->record != i)
			continue;
		song = lf_midi_bsa_get_song_name(bsa, i);
		hmi = lf_midi_bsa_get_hmi(bsa, i, &song_error);
		if (hmi == NULL) {
			g_printerr("lf-dump: %s\n", song_error->message);
			failures++;
			continue;
		}
		if (!dump_song(hmi, i, lf_midi_bsa_get_record_name(bsa, i), song,
		               opts->record >= 0, opts->out))
			failures++;
	}
	return failures == 0 ? LF_DUMP_EXIT_OK : LF_DUMP_EXIT_ERROR;
}
