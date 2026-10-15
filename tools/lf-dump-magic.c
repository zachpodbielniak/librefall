/*
 * lf-dump-magic.c - lf-dump: list the MAGIC.DEF item templates
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS).  One line per template with its used enchantment
 * slots as type:param.
 */

#include "lf-dump.h"

gint
lf_dump_cmd_magic(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfMagicDef) magic = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	magic = lf_magic_def_new_from_file(path, &error);
	if (magic == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	g_print("%u templates\n", lf_magic_def_get_count(magic));
	for (i = 0; i < lf_magic_def_get_count(magic); i++) {
		const LfMagicItemTemplate *t;
		const gchar *nick;
		guint e;

		if (opts->record >= 0 && (guint)opts->record != i)
			continue;
		t = lf_magic_def_get_template(magic, i);
		nick = lf_enum_to_nick(LF_TYPE_MAGIC_ITEM_TYPE, (gint)t->type);
		g_print("%3u  %-32s %-15s group %2u/%-2u uses %4d value %6d material %2u ench",
		        i, t->name, nick != NULL ? nick : "?", t->group, t->group_index,
		        t->uses, t->value, t->material);
		for (e = 0; e < LF_MAGIC_ITEM_ENCHANTMENT_COUNT; e++) {
			if (t->enchantment_types[e] >= 0)
				g_print(" %d:%d", t->enchantment_types[e], t->enchantment_params[e]);
		}
		g_print("\n");
	}
	return LF_DUMP_EXIT_OK;
}
