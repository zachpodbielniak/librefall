/*
 * lf-dump-mainquest.c - lf-dump: the main quest's story quests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS) by the M7 contract (U7.0); U7.1 (m7-mainquest)
 * owns it.  The path is an ARENA2 directory.  The contract's version
 * lists the story quests (QBN files whose names start with
 * LF_MAIN_QUEST_PREFIX) and the endings with their global quest
 * variables; U7.1 adds each quest's "play video" and "play song"
 * actions and which ending each ending video belongs to, read from the
 * user's quest data.
 */

#include "lf-dump.h"

#include <string.h>

/* g_ptr_array_sort() compare of gchar * elements */
static gint
compare_names(
	gconstpointer a,
	gconstpointer b
){
	return g_ascii_strcasecmp(*(const gchar * const *)a, *(const gchar * const *)b);
}

gint
lf_dump_cmd_mainquest(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GDir) dir = NULL;
	g_autoptr(GPtrArray) names = NULL;
	const gchar *entry;
	guint i;
	gint ending;

	(void)opts;
	dir = g_dir_open(path, 0, &error);
	if (dir == NULL) {
		g_printerr("lf-dump: mainquest: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	/* --- the story quests, by name --- */
	names = g_ptr_array_new_with_free_func(g_free);
	while ((entry = g_dir_read_name(dir)) != NULL) {
		gsize length;

		length = strlen(entry);
		if (length > 4 && g_ascii_strcasecmp(entry + length - 4, ".QBN") == 0 &&
		    lf_main_quest_is_story_quest(entry))
			g_ptr_array_add(names, g_strndup(entry, length - 4));
	}
	g_ptr_array_sort(names, compare_names);
	g_print("story quests: %u\n", names->len);
	for (i = 0; i < names->len; i++) {
		const gchar *name;

		name = (const gchar *)g_ptr_array_index(names, i);
		g_print("  %s%s\n", name, lf_main_quest_is_protected_quest(name) ? " (protected)" : "");
	}

	/* --- the endings and their global variables --- */
	g_print("endings: %d\n", LF_ENDING_COUNT);
	for (ending = (gint)LF_ENDING_DAGGERFALL; ending <= (gint)LF_ENDING_BLADES; ending++)
		g_print("  %-14s global %d\n", lf_enum_to_nick(LF_TYPE_ENDING, ending),
		        lf_ending_get_global_var((LfEnding)ending));
	return names->len > 0 ? LF_DUMP_EXIT_OK : LF_DUMP_EXIT_ERROR;
}
