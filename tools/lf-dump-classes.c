/*
 * lf-dump-classes.c - lf-dump: list CLASSES.DAT questionnaire results
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS).  Prints the header bytes and every
 * (warrior, rogue, mage) tally with the class it selects.
 */

#include "lf-dump.h"

gint
lf_dump_cmd_classes(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfClassesDat) classes = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	(void)opts;
	classes = lf_classes_dat_new_from_file(path, &error);
	if (classes == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	g_print("header:");
	for (i = 0; i < LF_CLASSES_DAT_HEADER_SIZE; i++)
		g_print(" %d", lf_classes_dat_get_header_byte(classes, i));
	g_print("\n%-6s %8s %6s %5s  %s\n", "tally", "warrior", "rogue", "mage", "class");
	for (i = 0; i < LF_CLASSES_DAT_RESULT_COUNT; i++) {
		guint w;
		guint r;
		guint m;

		lf_classes_dat_get_result(classes, i, &w, &r, &m);
		g_print("%-6u %8u %6u %5u  %d\n", i, w, r, m, lf_classes_dat_find_class(classes, w, r, m));
	}
	return LF_DUMP_EXIT_OK;
}
