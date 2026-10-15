/*
 * lf-dump-flc.c - lf-dump: list an FLC animation, export its frames
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS).  --out writes <file>_<frame>.png for every frame
 * (or just --frame); the ring frame is not exported, it reproduces
 * frame 0.
 */

#include "lf-dump.h"

gint
lf_dump_cmd_flc(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfFlcFile) flc = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *base = NULL;
	guint frames;
	guint frame;
	guint failures;

	flc = lf_flc_file_new_from_file(path, &error);
	if (flc == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	base = g_path_get_basename(path);
	frames = lf_flc_file_get_frame_count(flc);
	g_print("%s: %s %ux%u, %u frames%s, %.3f s per frame\n", base,
	        lf_flc_file_get_file_type(flc) == LF_FLC_MAGIC_FLC ? "FLC" : "FLI",
	        lf_flc_file_get_width(flc), lf_flc_file_get_height(flc), frames,
	        lf_flc_file_has_ring_frame(flc) ? " + ring frame" : "",
	        lf_flc_file_get_frame_delay(flc));

	if (opts->frame >= 0 && (guint)opts->frame >= frames) {
		g_printerr("lf-dump: %s has no frame %d\n", base, opts->frame);
		return LF_DUMP_EXIT_ERROR;
	}
	if (opts->out == NULL)
		return LF_DUMP_EXIT_OK;
	if (!lf_dump_prepare_out(opts->out))
		return LF_DUMP_EXIT_ERROR;

	failures = 0;
	for (frame = 0; frame < frames; frame++) {
		g_autoptr(GBytes) rgba = NULL;
		g_autoptr(GError) frame_error = NULL;
		g_autofree gchar *name = NULL;
		g_autofree gchar *file = NULL;

		if (opts->frame >= 0 && (guint)opts->frame != frame)
			continue;
		rgba = lf_flc_file_decode_frame_rgba(flc, frame, &frame_error);
		name = g_strdup_printf("%s_%02u.png", base, frame);
		file = g_build_filename(opts->out, name, NULL);
		if (rgba == NULL ||
		    !lf_dump_write_png(lf_flc_file_get_width(flc), lf_flc_file_get_height(flc),
		                       rgba, file, &frame_error)) {
			g_printerr("lf-dump: %s\n", frame_error->message);
			failures++;
		}
	}
	return failures == 0 ? LF_DUMP_EXIT_OK : LF_DUMP_EXIT_ERROR;
}
