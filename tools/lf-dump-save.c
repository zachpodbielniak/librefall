/*
 * lf-dump-save.c - lf-dump: a librefall save's versions and conversion
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand (U8.1); registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS).  FILE is a librefall save slot (<slot>.yaml or a
 * kept <slot>.vN.yaml): its slot, format version, every section's stored
 * and current version and the conversion steps a load would apply
 * (lf_save_describe_file(), which converts a copy in memory only).
 * Exits with LF_DUMP_EXIT_ERROR when the file is no save or its
 * conversion would fail.
 */

#include "lf-dump.h"

#include <string.h>

gint
lf_dump_cmd_save(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;

	(void)opts;
	text = lf_save_describe_file(path, &error);
	if (text == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	g_print("%s", text);
	return strstr(text, "conversion:  fails:") != NULL ? LF_DUMP_EXIT_ERROR : LF_DUMP_EXIT_OK;
}
