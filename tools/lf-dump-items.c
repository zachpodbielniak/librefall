/*
 * lf-dump-items.c - lf-dump items: FALL.EXE item templates
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS).  FILE is FALL.EXE, the DAGGER directory or the
 * ARENA2 directory (lf_items_file_find()).  Prints the detected version,
 * the size, SHA-256 and table offset (the three numbers a new row of
 * data/tables/fall-exe-versions.yaml needs) and one line per template;
 * --record N prints every field of template N.
 */

#include "lf-dump.h"

/* FALL.EXE itself, or found from a DAGGER or ARENA2 directory */
static gchar *
resolve_path(const gchar *path)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autofree gchar *arena2 = NULL;
	gchar *found;

	if (!g_file_test(path, G_FILE_TEST_IS_DIR))
		return g_strdup(path);

	/* a DAGGER directory: FALL.EXE beside its ARENA2 */
	found = lf_fs_find_child_ci(path, "FALL.EXE");
	if (found != NULL)
		return found;
	/* an ARENA2 directory: lf_items_file_find() looks beside and inside */
	vfs = lf_vfs_new(path);
	return lf_items_file_find(vfs);
}

/* every field of one template */
static void
print_template(const LfItemTemplate *t)
{
	g_print("index:                %d\n", t->index);
	g_print("name:                 %s\n", t->name);
	g_print("file offset:          %" G_GINT64_FORMAT "\n", t->file_offset);
	g_print("base weight:          %.2f kg\n", t->base_weight);
	g_print("hit points:           %d\n", t->hit_points);
	g_print("capacity or target:   %d\n", t->capacity_or_target);
	g_print("base price:           %d\n", t->base_price);
	g_print("enchantment points:   %d\n", t->enchantment_points);
	g_print("rarity:               %u\n", (guint)t->rarity);
	g_print("variants:             %u\n", (guint)t->variants);
	g_print("draw order or effect: %u\n", (guint)t->draw_order_or_effect);
	g_print("properties:           0x%02x%s%s%s%s\n", (guint)t->properties,
	        t->is_blunt_weapon ? " blunt-weapon" : "", t->is_liquid ? " liquid" : "",
	        t->is_one_handed ? " one-handed" : "", t->is_ingredient ? " ingredient" : "");
	g_print("world texture:        %d.%d\n", t->world_texture_archive, t->world_texture_record);
	g_print("inventory texture:    %d.%d\n", t->player_texture_archive, t->player_texture_record);
}

gint
lf_dump_cmd_items(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfItemsFile) items = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *file = NULL;
	guint i;

	file = resolve_path(path);
	if (file == NULL) {
		g_printerr("lf-dump: no FALL.EXE in or beside %s\n", path);
		return LF_DUMP_EXIT_ERROR;
	}
	items = lf_items_file_new_from_file(file, &error);
	if (items == NULL) {
		g_printerr("lf-dump: %s: %s\n", file, error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	if (opts->record >= 0) {
		const LfItemTemplate *t;

		t = lf_items_file_get_template(items, (guint)opts->record);
		if (t == NULL) {
			g_printerr("lf-dump: no item template %d (0 .. %u)\n", opts->record,
			           lf_items_file_get_count(items) - 1);
			return LF_DUMP_EXIT_ERROR;
		}
		print_template(t);
		return LF_DUMP_EXIT_OK;
	}

	{
		g_autoptr(GMappedFile) mapped = NULL;

		mapped = g_mapped_file_new(file, FALSE, NULL);
		g_print("%s\n", file);
		g_print("  version: %s\n", lf_items_file_get_version(items));
		g_print("  size:    %" G_GSIZE_FORMAT "\n",
		        mapped != NULL ? g_mapped_file_get_length(mapped) : (gsize)0);
		g_print("  sha256:  %s\n", lf_items_file_get_sha256(items));
		g_print("  offset:  %" G_GINT64_FORMAT "\n", lf_items_file_get_offset(items));
		g_print("  templates: %u\n\n", lf_items_file_get_count(items));
	}
	g_print("%5s  %-24s %9s %6s %9s %5s %4s %5s %8s %8s\n", "index", "name", "weight",
	        "hp", "price", "ench", "rar", "props", "world", "inv");
	for (i = 0; i < lf_items_file_get_count(items); i++) {
		const LfItemTemplate *t;
		g_autofree gchar *world = NULL;
		g_autofree gchar *inv = NULL;

		t = lf_items_file_get_template(items, i);
		world = g_strdup_printf("%d.%d", t->world_texture_archive, t->world_texture_record);
		inv = g_strdup_printf("%d.%d", t->player_texture_archive, t->player_texture_record);
		g_print("%5d  %-24s %9.2f %6d %9d %5d %4u  0x%02x %8s %8s\n", t->index, t->name,
		        t->base_weight, t->hit_points, t->base_price, t->enchantment_points,
		        (guint)t->rarity, (guint)t->properties, world, inv);
	}
	return LF_DUMP_EXIT_OK;
}
