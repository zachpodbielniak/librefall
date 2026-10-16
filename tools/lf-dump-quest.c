/*
 * lf-dump-quest.c - lf-dump: a quest's intermediate representation
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS) by the M6 contract for the M7 quest lane.  The
 * argument is a QBN file (its directory is ARENA2 and its base name the
 * quest) or a quest name (ARENA2 from $LIBREFALL_ARENA2).  The quest
 * loads through #LfQuestLibrary with --source and --dfu-path, so every
 * front end (QBN/QRC, Daggerfall Unity text, overrides) can be checked;
 * prints lf_quest_dump() and the front end's warnings.
 */

#include "lf-dump.h"

#include <string.h>

gint
lf_dump_cmd_quest(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfQuestLibrary) library = NULL;
	g_autoptr(LfQuest) quest = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *listing = NULL;
	const gchar * const *warnings;
	LfQuestSourceMode mode;
	guint i;

	mode = LF_QUEST_SOURCE_MODE_QBN;
	if (opts->source != NULL && !lf_quest_source_mode_parse(opts->source, &mode)) {
		g_printerr("lf-dump: --source expects qbn, dfu or qbn+dfu-override, got '%s'\n",
		           opts->source);
		return LF_DUMP_EXIT_USAGE;
	}

	/* a .QBN path names both the directory and the quest */
	if (g_str_has_suffix(path, ".QBN") || g_str_has_suffix(path, ".qbn")) {
		g_autofree gchar *base = NULL;

		arena2 = g_path_get_dirname(path);
		base = g_path_get_basename(path);
		name = g_strndup(base, strlen(base) - 4);
	} else {
		arena2 = g_strdup(g_getenv("LIBREFALL_ARENA2"));
		name = g_strdup(path);
	}
	if (arena2 == NULL && mode != LF_QUEST_SOURCE_MODE_DFU) {
		g_printerr("lf-dump: quest %s: give a .QBN path or set LIBREFALL_ARENA2\n", path);
		return LF_DUMP_EXIT_USAGE;
	}

	library = lf_quest_library_new(arena2, opts->dfu_path, mode, &error);
	if (library == NULL) {
		g_printerr("lf-dump: quest: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	quest = lf_quest_library_load(library, name, &error);
	if (quest == NULL) {
		g_printerr("lf-dump: quest %s: %s\n", name, error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	listing = lf_quest_dump(quest);
	g_print("%s", listing);
	warnings = lf_quest_get_warnings(quest);
	for (i = 0; warnings != NULL && warnings[i] != NULL; i++)
		g_print("warning: %s\n", warnings[i]);
	return LF_DUMP_EXIT_OK;
}
