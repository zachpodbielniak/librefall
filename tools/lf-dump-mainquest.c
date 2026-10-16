/*
 * lf-dump-mainquest.c - lf-dump: the main quest's story quests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS) by the M7 contract (U7.0); U7.1 (m7-mainquest)
 * owns it.  The path is an ARENA2 directory (--source and --dfu-path
 * pick the quest source as for "quest").  It lists:
 *
 *   - the story quests (names starting with LF_MAIN_QUEST_PREFIX), the
 *     protected ones marked, each with its "play video" and "play song"
 *     actions (task: what);
 *   - the endings: each ending's global variable, the quest whose
 *     global-var task sets it and the videos that task plays (the ending
 *     cinematic LfMainQuest marks), read from the user's quest data;
 *   - the story's hard-coded facts (the story dungeons' map ids, the
 *     special areas) from data/tables/main-quest.yaml.
 *
 * Exit status: 0 when story quests were found, 1 otherwise.
 */

#include "lf-dump.h"

#include <string.h>

/* what one story quest plays: "task: play video 14", ... */
static void
print_media(LfQuest *quest)
{
	guint t;

	for (t = 0; t < lf_quest_get_task_count(quest); t++) {
		const LfQuestTask *task;
		guint a;

		task = lf_quest_get_task(quest, t);
		for (a = 0; a < lf_quest_get_task_action_count(quest, t); a++) {
			const LfQuestAction *action;

			action = lf_quest_get_task_action(quest, t, a);
			if (action == NULL || action->n_args == 0)
				continue;
			if (action->op == LF_QUEST_OP_PLAY_VIDEO && action->args[0].kind == LF_QUEST_ARG_INT)
				g_print("      %-10s play video %" G_GINT64_FORMAT " (ANIM%04d.VID)\n", task->name,
				        action->args[0].value, (gint)action->args[0].value);
			else if (action->op == LF_QUEST_OP_PLAY_SONG && action->args[0].text != NULL) {
				g_autofree gchar *file = NULL;

				file = lf_main_quest_song_to_file(action->args[0].text);
				g_print("      %-10s play song %s (%s)\n", task->name, action->args[0].text,
				        file != NULL ? file : "unknown");
			}
		}
	}
}

/*
 * the ending's quest and its cinematic: the global-var task on the
 * ending's global and the videos it plays
 */
static void
print_ending(
	GPtrArray *quests,
	LfEnding   ending
){
	gint global;
	gboolean found;
	guint q;

	global = lf_ending_get_global_var(ending);
	g_print("  %-14s global %2d", lf_enum_to_nick(LF_TYPE_ENDING, (gint)ending), global);
	found = FALSE;
	for (q = 0; q < quests->len; q++) {
		LfQuest *quest;
		guint t;

		quest = (LfQuest *)g_ptr_array_index(quests, q);
		for (t = 0; t < lf_quest_get_task_count(quest); t++) {
			const LfQuestTask *task;
			guint a;

			task = lf_quest_get_task(quest, t);
			if (task->kind != LF_QUEST_TASK_GLOBAL_VAR || task->global_var != global)
				continue;
			for (a = 0; a < lf_quest_get_task_action_count(quest, t); a++) {
				const LfQuestAction *action;

				action = lf_quest_get_task_action(quest, t, a);
				if (action == NULL || action->op != LF_QUEST_OP_PLAY_VIDEO || action->n_args == 0)
					continue;
				g_print("  set by %s %s, cinematic ANIM%04d.VID", lf_quest_get_name(quest),
				        task->name, (gint)action->args[0].value);
				found = TRUE;
			}
		}
	}
	if (!found)
		g_print("  (no quest plays its cinematic)");
	g_print("\n");
}

/* the integers of a main-quest.yaml sequence, one line */
static void
print_table_list(
	const gchar *label,
	const gchar *path
){
	g_autoptr(GVariant) list = NULL;
	gsize i;

	list = lf_tables_lookup(lf_tables_get_default(), "main-quest", path);
	g_print("%s:", label);
	for (i = 0; list != NULL && g_variant_is_of_type(list, G_VARIANT_TYPE("av")) &&
	            i < g_variant_n_children(list); i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) value = NULL;

		boxed = g_variant_get_child_value(list, i);
		value = g_variant_get_variant(boxed);
		if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
			g_print(" %" G_GINT64_FORMAT, g_variant_get_int64(value));
		else if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
			g_print(" %s", g_variant_get_string(value, NULL));
	}
	g_print("\n");
}

gint
lf_dump_cmd_mainquest(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfQuestLibrary) library = NULL;
	g_autoptr(GPtrArray) quests = NULL;
	g_auto(GStrv) names = NULL;
	LfQuestSourceMode mode;
	guint count;
	guint i;
	gint ending;

	mode = LF_QUEST_SOURCE_MODE_QBN;
	if (opts->source != NULL && !lf_quest_source_mode_parse(opts->source, &mode)) {
		g_printerr("lf-dump: --source expects qbn, dfu or qbn+dfu-override, got '%s'\n",
		           opts->source);
		return LF_DUMP_EXIT_USAGE;
	}
	library = lf_quest_library_new(path, opts->dfu_path, mode, &error);
	if (library == NULL) {
		g_printerr("lf-dump: mainquest: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	/* --- the story quests, by name, with their media --- */
	names = lf_quest_library_list(library);
	quests = g_ptr_array_new_with_free_func(g_object_unref);
	count = 0;
	for (i = 0; names[i] != NULL; i++) {
		if (lf_main_quest_is_story_quest(names[i]))
			count++;
	}
	g_print("story quests: %u\n", count);
	for (i = 0; names[i] != NULL; i++) {
		g_autoptr(GError) local = NULL;
		LfQuest *quest;

		if (!lf_main_quest_is_story_quest(names[i]))
			continue;
		g_print("  %s%s\n", names[i], lf_main_quest_is_protected_quest(names[i]) ? " (protected)" : "");
		quest = lf_quest_library_load(library, names[i], &local);
		if (quest == NULL) {
			g_print("      (does not load: %s)\n", local->message);
			continue;
		}
		print_media(quest);
		g_ptr_array_add(quests, quest);
	}

	/* --- the endings and their cinematics --- */
	g_print("endings: %d\n", LF_ENDING_COUNT);
	for (ending = (gint)LF_ENDING_DAGGERFALL; ending <= (gint)LF_ENDING_BLADES; ending++)
		print_ending(quests, (LfEnding)ending);

	/* --- the hard-coded facts --- */
	print_table_list("story dungeons (map ids)", "story-dungeons");
	print_table_list("special areas", "special-areas");
	g_print("mantellan crux: place %d (classic 0xc352/0xfa01 -> %d)\n",
	        LF_MAIN_QUEST_MANTELLAN_CRUX_SITE, lf_main_quest_resolve_place(0xc352, -1535));
	return count > 0 ? LF_DUMP_EXIT_OK : LF_DUMP_EXIT_ERROR;
}
