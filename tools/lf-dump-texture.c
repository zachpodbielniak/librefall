/*
 * lf-dump-texture.c - lf-dump: list a TEXTURE archive, export frames as PNG
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS).  Moved out of lf-dump.c in M2 (U2.0) without
 * behaviour change.
 */

#include "lf-dump.h"

#include <graylib.h>

static LfPalette *
load_texture_palette(
	const LfDumpOptions  *opts,
	const gchar          *texture_path,
	GError              **error
){
	g_autofree gchar *dir = NULL;
	g_autofree gchar *col = NULL;

	if (opts->palette != NULL)
		return lf_palette_new_from_file(opts->palette, error);

	dir = g_path_get_dirname(texture_path);
	col = lf_fs_find_child_ci(dir, "ART_PAL.COL");
	if (col == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "no ART_PAL.COL next to %s; pass --palette", texture_path);
		return NULL;
	}
	return lf_palette_new_from_file(col, error);
}

/*
 * export_png:
 * Expands the indexed frame through the palette (index 0 transparent,
 * as Daggerfall draws flats) and writes it with graylib.
 */
static gboolean
export_png(
	LfIndexedImage  *image,
	LfPalette       *palette,
	const gchar     *path,
	GError         **error
){
	g_autoptr(GBytes) rgba = NULL;
	g_autoptr(GrlImage) out = NULL;

	rgba = lf_indexed_image_to_rgba(image, palette, LF_TRANSPARENT_INDEX);
	out = grl_image_new_from_pixels((gint)lf_indexed_image_get_width(image),
	                                (gint)lf_indexed_image_get_height(image),
	                                GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
	                                (const guint8 *)g_bytes_get_data(rgba, NULL));
	if (out == NULL || !grl_image_export(out, path)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot write %s", path);
		return FALSE;
	}
	return TRUE;
}

gint
lf_dump_cmd_texture(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfTextureFile) tex = NULL;
	g_autoptr(LfPalette) palette = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *base = NULL;
	guint record;
	guint failures;

	tex = lf_texture_file_new_from_file(path, &error);
	if (tex == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	if (opts->out != NULL) {
		palette = load_texture_palette(opts, path, &error);
		if (palette == NULL) {
			g_printerr("lf-dump: %s\n", error->message);
			return LF_DUMP_EXIT_ERROR;
		}
		if (g_mkdir_with_parents(opts->out, 0755) != 0) {
			g_printerr("lf-dump: cannot create %s\n", opts->out);
			return LF_DUMP_EXIT_ERROR;
		}
	}

	base = g_path_get_basename(path);
	g_print("%s \"%s\": %u records\n", base, lf_texture_file_get_description(tex),
	        lf_texture_file_get_record_count(tex));

	failures = 0;
	for (record = 0; record < lf_texture_file_get_record_count(tex); record++) {
		guint w;
		guint h;
		gint ox;
		gint oy;
		gint sx;
		gint sy;
		guint frames;
		guint frame;

		if (opts->record >= 0 && (guint)opts->record != record)
			continue;

		lf_texture_file_get_size(tex, record, &w, &h);
		lf_texture_file_get_offset(tex, record, &ox, &oy);
		lf_texture_file_get_scale(tex, record, &sx, &sy);
		frames = lf_texture_file_get_frame_count(tex, record);
		g_print("  %3u  %4ux%-4u frames %-3u offset %d,%d scale %d,%d\n",
		        record, w, h, frames, ox, oy, sx, sy);

		if (opts->out == NULL)
			continue;

		/* export every requested frame as <archive>_<record>-<frame>.png */
		for (frame = 0; frame < frames; frame++) {
			g_autoptr(LfIndexedImage) image = NULL;
			g_autoptr(GError) frame_error = NULL;
			g_autofree gchar *name = NULL;
			g_autofree gchar *file = NULL;

			if (opts->frame >= 0 && (guint)opts->frame != frame)
				continue;

			image = lf_texture_file_get_frame(tex, record, frame, &frame_error);
			if (image == NULL) {
				g_printerr("lf-dump: %s\n", frame_error->message);
				failures++;
				continue;
			}

			name = g_strdup_printf("%s_%u-%u.png", base, record, frame);
			file = g_build_filename(opts->out, name, NULL);
			if (!export_png(image, palette, file, &frame_error)) {
				g_printerr("lf-dump: %s\n", frame_error->message);
				failures++;
			}
		}
	}

	return failures == 0 ? LF_DUMP_EXIT_OK : LF_DUMP_EXIT_ERROR;
}
