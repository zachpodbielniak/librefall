/*
 * lf-dump-spells.c - lf-dump: list the SPELLS.STD standard spells
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS).  One line per spell; --record N (a file
 * position) adds the effect slots of that spell.
 */

#include "lf-dump.h"

gint
lf_dump_cmd_spells(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfSpellsStd) spells = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	spells = lf_spells_std_new_from_file(path, &error);
	if (spells == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	g_print("%u spells\n", lf_spells_std_get_count(spells));
	for (i = 0; i < lf_spells_std_get_count(spells); i++) {
		const LfSpellRecord *s;
		guint e;

		if (opts->record >= 0 && (guint)opts->record != i)
			continue;
		s = lf_spells_std_get_record(spells, i);
		g_print("%3u  index %3u  %-25s element %u range %u cost %4u icon %3u effects",
		        i, s->index, s->name, s->element, s->range_type, s->cost, s->icon);
		for (e = 0; e < LF_SPELL_EFFECT_COUNT; e++)
			g_print(" %d/%d", s->effects[e].type, s->effects[e].subtype);
		g_print("\n");
		if (opts->record < 0)
			continue;
		for (e = 0; e < LF_SPELL_EFFECT_COUNT; e++) {
			const LfSpellEffect *x;

			x = lf_spell_record_get_effect(s, e);
			if (x->type < 0)
				continue;
			g_print("     slot %u: duration %u+%u/%u chance %u+%u/%u magnitude %u-%u + %u-%u/%u\n", e,
			        x->duration_base, x->duration_mod, x->duration_per_level,
			        x->chance_base, x->chance_mod, x->chance_per_level,
			        x->magnitude_base_low, x->magnitude_base_high,
			        x->magnitude_level_base, x->magnitude_level_high, x->magnitude_per_level);
		}
	}
	return LF_DUMP_EXIT_OK;
}
