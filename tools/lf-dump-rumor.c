/*
 * lf-dump-rumor.c - lf-dump: list the records of a RUMOR.DAT
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS).  RUMOR.DAT lives in classic save directories
 * (SAVEn/RUMOR.DAT).  --record N prints the text of record N.
 */

#include "lf-dump.h"

/* prints the text tokens of @rec on one line */
static void
print_text(const LfRumorRecord *rec)
{
	g_autoptr(GPtrArray) tokens = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	tokens = lf_rumor_record_get_tokens(rec, &error);
	if (tokens == NULL) {
		g_print("  ! %s\n", error->message);
		return;
	}
	g_print("  ");
	for (i = 0; i < tokens->len; i++) {
		const LfTextToken *t;

		t = (const LfTextToken *)g_ptr_array_index(tokens, i);
		if (t->type == LF_TEXT_TOKEN_TEXT)
			g_print("%s", t->text);
		else
			g_print("<%s>", lf_enum_to_nick(LF_TYPE_TEXT_TOKEN_TYPE, (gint)t->type));
	}
	g_print("\n");
}

gint
lf_dump_cmd_rumor(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfRumorFile) rumors = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	rumors = lf_rumor_file_new_from_file(path, &error);
	if (rumors == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	g_print("%u rumors\n", lf_rumor_file_get_count(rumors));
	for (i = 0; i < lf_rumor_file_get_count(rumors); i++) {
		const LfRumorRecord *r;
		const gchar *nick;

		if (opts->record >= 0 && (guint)opts->record != i)
			continue;
		r = lf_rumor_file_get_record(rumors, i);
		nick = lf_enum_to_nick(LF_TYPE_RUMOR_TYPE, (gint)r->type);
		g_print("%4u  type %u%s%s%s factions %u/%u region %u flags 0x%02x quest %u '%s' npc %u limit %u text %"
		        G_GSIZE_FORMAT "\n", i, r->type, nick != NULL ? " (" : "", nick != NULL ? nick : "",
		        nick != NULL ? ")" : "", r->faction1, r->faction2, r->region, r->flags, r->quest_id,
		        r->quest_name, r->npc_id, r->time_limit, g_bytes_get_size(r->text));
		if (opts->record >= 0)
			print_text(r);
	}
	return LF_DUMP_EXIT_OK;
}
