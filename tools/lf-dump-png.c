/*
 * lf-dump-png.c - lf-dump: shared PNG writer for the image subcommands
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not a subcommand: a helper linked into lf-dump with the subcommand
 * files (texture, vid, flc).  Declared in tools/lf-dump.h.
 */

#include "lf-dump.h"

#include <graylib.h>

/*
 * lf_dump_write_png:
 * Writes @rgba (@width x @height RGBA8) as a PNG through graylib.
 */
gboolean
lf_dump_write_png(
	guint         width,
	guint         height,
	GBytes       *rgba,
	const gchar  *path,
	GError      **error
){
	g_autoptr(GrlImage) out = NULL;

	out = grl_image_new_from_pixels((gint)width, (gint)height,
	                                GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
	                                (const guint8 *)g_bytes_get_data(rgba, NULL));
	if (out == NULL || !grl_image_export(out, path)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot write %s", path);
		return FALSE;
	}
	return TRUE;
}

/*
 * lf_dump_prepare_out:
 * Creates the --out directory (and parents); prints the failure.
 */
gboolean
lf_dump_prepare_out(const gchar *dir)
{
	if (g_mkdir_with_parents(dir, 0755) != 0) {
		g_printerr("lf-dump: cannot create %s\n", dir);
		return FALSE;
	}
	return TRUE;
}
