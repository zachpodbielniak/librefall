/*
 * lf-dump-bsa.c - lf-dump: list the records of a BSA archive
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS).  Moved out of lf-dump.c in M2 (U2.0) without
 * behaviour change.
 */

#include "lf-dump.h"

gint
lf_dump_cmd_bsa(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfBsaFile) bsa = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	(void)opts;
	bsa = lf_bsa_file_new_from_file(path, &error);
	if (bsa == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	g_print("%s: %u records, %s directory\n", lf_bsa_file_get_name(bsa),
	        lf_bsa_file_get_count(bsa),
	        lf_enum_to_nick(LF_TYPE_BSA_DIRECTORY_TYPE,
	                        (gint)lf_bsa_file_get_directory_type(bsa)));
	for (i = 0; i < lf_bsa_file_get_count(bsa); i++)
		g_print("%6u  %-16s %10" G_GSIZE_FORMAT "\n", i,
		        lf_bsa_file_get_record_name(bsa, i),
		        lf_bsa_file_get_record_size(bsa, i));
	return LF_DUMP_EXIT_OK;
}
