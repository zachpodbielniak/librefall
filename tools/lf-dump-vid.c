/*
 * lf-dump-vid.c - lf-dump: list a VID cinematic, export frames and audio
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS).  Prints the header, frame and audio totals and,
 * with --frame, one frame's details.  --out writes
 * <file>_<frame>.png for every frame (or just --frame) and the
 * soundtrack as <file>.wav.
 */

#include "lf-dump.h"

#include <string.h>

#define WAV_HEADER_SIZE (44)

static void
put_le(
	guint8  *dst,
	guint32  v,
	guint    bytes
){
	guint i;

	for (i = 0; i < bytes; i++)
		dst[i] = (guint8)((v >> (8 * i)) & 0xFF);
}

/*
 * write_wav:
 * The audio as a mono 8-bit PCM WAV file at LF_VID_SAMPLE_RATE.
 */
static gboolean
write_wav(
	GBytes       *pcm,
	const gchar  *path,
	GError      **error
){
	g_autofree guint8 *wav = NULL;
	const guint8 *data;
	gsize length;

	data = (const guint8 *)g_bytes_get_data(pcm, &length);
	wav = (guint8 *)g_malloc(WAV_HEADER_SIZE + length);
	memcpy(wav, "RIFF", 4);
	put_le(wav + 4, (guint32)(length + 36), 4);
	memcpy(wav + 8, "WAVEfmt ", 8);
	put_le(wav + 16, 16, 4);
	put_le(wav + 20, 1, 2);
	put_le(wav + 22, 1, 2);
	put_le(wav + 24, LF_VID_SAMPLE_RATE, 4);
	put_le(wav + 28, LF_VID_SAMPLE_RATE, 4);
	put_le(wav + 32, 1, 2);
	put_le(wav + 34, 8, 2);
	memcpy(wav + 36, "data", 4);
	put_le(wav + 40, (guint32)length, 4);
	if (length > 0)
		memcpy(wav + WAV_HEADER_SIZE, data, length);
	return g_file_set_contents(path, (const gchar *)wav,
	                           (gssize)(WAV_HEADER_SIZE + length), error);
}

gint
lf_dump_cmd_vid(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfVidFile) vid = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) audio = NULL;
	g_autofree gchar *base = NULL;
	guint frames;
	guint frame;
	guint failures;

	vid = lf_vid_file_new_from_file(path, &error);
	if (vid == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	base = g_path_get_basename(path);
	frames = lf_vid_file_get_frame_count(vid);
	audio = lf_vid_file_get_audio(vid);
	g_print("%s: %ux%u, %u frames (header %u), %.2f s, global delay %u\n",
	        base, lf_vid_file_get_width(vid), lf_vid_file_get_height(vid), frames,
	        lf_vid_file_get_header_frame_count(vid), lf_vid_file_get_duration(vid),
	        lf_vid_file_get_global_delay(vid));
	g_print("  audio: %u blocks, %" G_GSIZE_FORMAT " samples (%.2f s) at %u Hz\n",
	        lf_vid_file_get_audio_block_count(vid), g_bytes_get_size(audio),
	        (gdouble)g_bytes_get_size(audio) / LF_VID_SAMPLE_RATE, LF_VID_SAMPLE_RATE);

	if (opts->frame >= 0) {
		if ((guint)opts->frame >= frames) {
			g_printerr("lf-dump: %s has no frame %d\n", base, opts->frame);
			return LF_DUMP_EXIT_ERROR;
		}
		g_print("  frame %d: delay %u, %.4f s, audio offset %" G_GSIZE_FORMAT "\n",
		        opts->frame, lf_vid_file_get_frame_delay(vid, (guint)opts->frame),
		        lf_vid_file_get_frame_duration(vid, (guint)opts->frame),
		        lf_vid_file_get_frame_audio_offset(vid, (guint)opts->frame));
	}

	if (opts->out == NULL)
		return LF_DUMP_EXIT_OK;
	if (!lf_dump_prepare_out(opts->out))
		return LF_DUMP_EXIT_ERROR;

	/* frames in order, so each decode continues from the previous one */
	failures = 0;
	for (frame = 0; frame < frames; frame++) {
		g_autoptr(GBytes) rgba = NULL;
		g_autoptr(GError) frame_error = NULL;
		g_autofree gchar *name = NULL;
		g_autofree gchar *file = NULL;

		if (opts->frame >= 0 && (guint)opts->frame != frame)
			continue;
		rgba = lf_vid_file_decode_frame_rgba(vid, frame, &frame_error);
		name = g_strdup_printf("%s_%04u.png", base, frame);
		file = g_build_filename(opts->out, name, NULL);
		if (rgba == NULL ||
		    !lf_dump_write_png(lf_vid_file_get_width(vid), lf_vid_file_get_height(vid),
		                       rgba, file, &frame_error)) {
			g_printerr("lf-dump: %s\n", frame_error->message);
			failures++;
		}
	}

	if (opts->frame < 0) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *file = NULL;

		name = g_strdup_printf("%s.wav", base);
		file = g_build_filename(opts->out, name, NULL);
		if (!write_wav(audio, file, &error)) {
			g_printerr("lf-dump: %s\n", error->message);
			failures++;
		}
	}

	return failures == 0 ? LF_DUMP_EXIT_OK : LF_DUMP_EXIT_ERROR;
}
