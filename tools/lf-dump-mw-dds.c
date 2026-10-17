/*
 * lf-dump-mw-dds.c - lf-dump: inspect a DDS texture, convert it to PNG
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h (M9 U9.4).
 * Decoding is libregnum's LrgDdsImage.
 */

#include "lf-dump.h"

#include <string.h>

gint
lf_dump_cmd_mw_dds(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LrgDdsImage) dds = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *label = NULL;
	guint level;
	guint i;

	bytes = lf_dump_mw_load(opts, path, &label);
	if (bytes == NULL)
		return LF_DUMP_EXIT_ERROR;
	dds = lrg_dds_image_new_from_bytes(bytes, &error);
	if (dds == NULL) {
		g_printerr("lf-dump: %s: %s\n", label, error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	g_print("%s: %u x %u, %s%s, %u mip levels\n", label, lrg_dds_image_get_width(dds),
	        lrg_dds_image_get_height(dds),
	        lf_enum_to_nick(LRG_TYPE_DDS_FORMAT, (gint)lrg_dds_image_get_format(dds)),
	        lrg_dds_image_has_alpha(dds) ? " (alpha)" : "", lrg_dds_image_get_mip_count(dds));
	for (i = 0; i < lrg_dds_image_get_mip_count(dds); i++) {
		guint w;
		guint h;

		lrg_dds_image_get_mip_size(dds, i, &w, &h);
		g_print("  level %u: %u x %u\n", i, w, h);
	}

	if (opts->out == NULL)
		return LF_DUMP_EXIT_OK;

	level = opts->frame >= 0 ? (guint)opts->frame : 0;
	{
		g_autoptr(GBytes) rgba = NULL;
		g_autofree gchar *base = NULL;
		g_autofree gchar *file = NULL;
		g_autofree gchar *out = NULL;
		guint w;
		guint h;
		gchar *dot;

		rgba = lrg_dds_image_decode(dds, level, &error);
		if (rgba == NULL) {
			g_printerr("lf-dump: %s: %s\n", label, error->message);
			return LF_DUMP_EXIT_ERROR;
		}
		if (!lf_dump_prepare_out(opts->out))
			return LF_DUMP_EXIT_ERROR;
		lrg_dds_image_get_mip_size(dds, level, &w, &h);
		base = g_path_get_basename(label);
		dot = strrchr(base, '.');
		if (dot != NULL)
			*dot = '\0';
		file = level > 0 ? g_strdup_printf("%s-mip%u.png", base, level)
		                 : g_strdup_printf("%s.png", base);
		out = g_build_filename(opts->out, file, NULL);
		if (!lf_dump_write_png(w, h, rgba, out, &error)) {
			g_printerr("lf-dump: %s\n", error->message);
			return LF_DUMP_EXIT_ERROR;
		}
		g_print("wrote %s\n", out);
	}
	return LF_DUMP_EXIT_OK;
}
