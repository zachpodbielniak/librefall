/*
 * lf-dump-namegen.c - lf-dump: list the NAMEGEN.DAT name part banks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS).  --record N limits the output to bank N.
 */

#include "lf-dump.h"

gint
lf_dump_cmd_namegen(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfNamegenFile) namegen = NULL;
	g_autoptr(GError) error = NULL;
	guint b;

	namegen = lf_namegen_file_new_from_file(path, &error);
	if (namegen == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	for (b = 0; b < LF_NAME_BANK_COUNT; b++) {
		guint s;

		if (opts->record >= 0 && (guint)opts->record != b)
			continue;
		g_print("bank %u %s: %u sets\n", b, lf_enum_to_nick(LF_TYPE_NAME_BANK, (gint)b),
		        lf_namegen_file_get_set_count(namegen, (LfNameBank)b));
		for (s = 0; s < lf_namegen_file_get_set_count(namegen, (LfNameBank)b); s++) {
			g_autofree gchar *joined = NULL;

			joined = g_strjoinv(", ", (gchar **)lf_namegen_file_get_parts(namegen, (LfNameBank)b, s));
			g_print("  set %u (%u): %s\n", s,
			        lf_namegen_file_get_part_count(namegen, (LfNameBank)b, s), joined);
		}
	}
	return LF_DUMP_EXIT_OK;
}
