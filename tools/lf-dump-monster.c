/*
 * lf-dump-monster.c - lf-dump monster: MONSTER.BSA
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS).  FILE is MONSTER.BSA (or the ARENA2 directory
 * holding it).  Without --record: every record of the archive, and one
 * summary line per monster career 0 .. 42.  --record ID prints every
 * field of ENEMY<ID>.CFG.
 */

#include "lf-dump-career.h"

/* MONSTER.BSA itself, or ARENA2/MONSTER.BSA for a directory */
static gchar *
resolve_path(const gchar *path)
{
	if (g_file_test(path, G_FILE_TEST_IS_DIR))
		return lf_fs_find_child_ci(path, "MONSTER.BSA");
	return g_strdup(path);
}

gint
lf_dump_cmd_monster(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfMonsterFile) monsters = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *file = NULL;
	LfBsaFile *bsa;
	guint careers;
	guint i;

	file = resolve_path(path);
	if (file == NULL) {
		g_printerr("lf-dump: no MONSTER.BSA in %s\n", path);
		return LF_DUMP_EXIT_ERROR;
	}
	monsters = lf_monster_file_new_from_file(file, &error);
	if (monsters == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	/* one career in full */
	if (opts->record >= 0) {
		g_autoptr(LfCareer) career = NULL;

		career = lf_monster_file_get_career(monsters, (guint)opts->record, &error);
		if (career == NULL) {
			g_printerr("lf-dump: %s\n", error->message);
			return LF_DUMP_EXIT_ERROR;
		}
		g_print("monster:                %d\n", opts->record);
		lf_dump_print_career(career);
		return LF_DUMP_EXIT_OK;
	}

	/* the archive, then the careers */
	bsa = lf_monster_file_get_bsa_file(monsters);
	g_print("%s: %u records\n", file, lf_monster_file_get_count(monsters));
	for (i = 0; i < lf_bsa_file_get_count(bsa); i++)
		g_print("%6u  %-16s %8" G_GSIZE_FORMAT "\n", i,
		        lf_bsa_file_get_record_name(bsa, i),
		        lf_bsa_file_get_record_size(bsa, i));

	g_print("\nmonster careers (hp/level = 1d8 hit point dice; attributes: str int wil agi end per spd luc)\n");
	careers = 0;
	for (i = 0; i < LF_MONSTER_FILE_MONSTER_COUNT; i++) {
		g_autoptr(LfCareer) career = NULL;
		g_autofree gchar *label = NULL;

		label = g_strdup_printf("ENEMY%03u.CFG", i);
		if (!lf_monster_file_has_monster(monsters, i)) {
			g_print("%-14s (missing)\n", label);
			continue;
		}
		career = lf_monster_file_get_career(monsters, i, &error);
		if (career == NULL) {
			g_print("%-14s %s\n", label, error->message);
			g_clear_error(&error);
			continue;
		}
		lf_dump_print_career_line(label, career);
		careers++;
	}
	g_print("%u of %d monster careers decoded\n", careers, LF_MONSTER_FILE_MONSTER_COUNT);
	return careers == LF_MONSTER_FILE_MONSTER_COUNT ? LF_DUMP_EXIT_OK : LF_DUMP_EXIT_ERROR;
}
