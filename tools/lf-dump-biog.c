/*
 * lf-dump-biog.c - lf-dump: list a BIOG??T0.TXT biography questionnaire
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS).  Prints every question with its answers and their
 * parsed effects; --record N limits the output to question N (0-based).
 */

#include "lf-dump.h"

/* prints one effect line with its parsed kind */
static void
print_effect(const gchar *line)
{
	g_autoptr(LfBiogEffect) effect = NULL;
	g_autoptr(GError) error = NULL;

	effect = lf_biog_effect_parse(line, &error);
	if (effect == NULL) {
		g_print("        %-24s  ! %s\n", line, error->message);
		return;
	}
	g_print("        %-24s  %s id=%d value=%d extra=%d\n", line,
	        lf_enum_to_nick(LF_TYPE_BIOG_EFFECT_KIND, (gint)effect->kind),
	        effect->id, effect->value, effect->extra);
}

gint
lf_dump_cmd_biog(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfBiogFile) biog = NULL;
	g_autoptr(GError) error = NULL;
	guint q;

	biog = lf_biog_file_new_from_file(path, &error);
	if (biog == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	g_print("%u questions, backstory id %d\n", lf_biog_file_get_question_count(biog),
	        lf_biog_file_get_backstory_id(biog));
	for (q = 0; q < lf_biog_file_get_question_count(biog); q++) {
		guint a;

		if (opts->record >= 0 && (guint)opts->record != q)
			continue;
		g_print("%2u. %s %s\n", q + 1, lf_biog_file_get_question_line(biog, q, 0),
		        lf_biog_file_get_question_line(biog, q, 1));
		for (a = 0; a < lf_biog_file_get_answer_count(biog, q); a++) {
			const gchar * const *effects;
			guint e;

			g_print("    %c. %s\n", (gchar)('a' + a), lf_biog_file_get_answer_text(biog, q, a));
			effects = lf_biog_file_get_answer_effects(biog, q, a);
			for (e = 0; effects[e] != NULL; e++)
				print_effect(effects[e]);
		}
	}
	return LF_DUMP_EXIT_OK;
}
