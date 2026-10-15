/*
 * lf-dump-faction.c - lf-dump: print the FACTION.TXT faction tree
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS).  Prints the tree indented by depth;
 * --record ID prints every field of one faction instead.
 */

#include "lf-dump.h"

static void
print_details(const LfFactionData *f)
{
	g_print("#%d %s\n", f->id, f->name != NULL ? f->name : "(unnamed)");
	g_print("  parent %d type %d rep %d summon %d region %d power %d flags %d ruler %d\n",
	        f->parent, f->type, f->rep, f->summon, f->region, f->power, f->flags, f->ruler);
	g_print("  allies %d %d %d enemies %d %d %d\n",
	        f->ally1, f->ally2, f->ally3, f->enemy1, f->enemy2, f->enemy3);
	g_print("  face %d race %d flat1 %d/%d flat2 %d/%d\n", f->face, f->race,
	        lf_faction_flat_archive(f->flat1), lf_faction_flat_record(f->flat1),
	        lf_faction_flat_archive(f->flat2), lf_faction_flat_record(f->flat2));
	g_print("  sgroup %d ggroup %d minf %d maxf %d vam %d rank %d\n",
	        f->sgroup, f->ggroup, f->minf, f->maxf, f->vam, f->rank);
}

/* prints @id and its descendants, @depth levels deep */
static void
print_tree(
	LfFactionFile *factions,
	gint           id,
	guint          depth
){
	g_autoptr(GArray) children = NULL;
	const LfFactionData *f;
	guint i;

	f = lf_faction_file_lookup(factions, id);
	g_print("%*s#%d %s\n", (gint)(depth * 2), "", id,
	        f->name != NULL ? f->name : "(unnamed)");
	if (depth > 64)
		return;
	children = lf_faction_file_get_children(factions, id);
	for (i = 0; i < children->len; i++)
		print_tree(factions, g_array_index(children, gint, i), depth + 1);
}

gint
lf_dump_cmd_faction(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfFactionFile) factions = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	factions = lf_faction_file_new_from_file(path, &error);
	if (factions == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	if (opts->record >= 0) {
		const LfFactionData *f;

		f = lf_faction_file_lookup(factions, opts->record);
		if (f == NULL) {
			g_printerr("lf-dump: no faction #%d\n", opts->record);
			return LF_DUMP_EXIT_ERROR;
		}
		print_details(f);
		return LF_DUMP_EXIT_OK;
	}

	g_print("%u factions\n", lf_faction_file_get_count(factions));
	for (i = 0; i < lf_faction_file_get_count(factions); i++) {
		const LfFactionData *f;

		/* roots: a parent that does not exist (0 normally), or itself */
		f = lf_faction_file_get_faction(factions, i);
		if (f->parent == f->id || lf_faction_file_lookup(factions, f->parent) == NULL)
			print_tree(factions, f->id, 0);
	}
	return LF_DUMP_EXIT_OK;
}
