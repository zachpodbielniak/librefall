/*
 * lf-dump-mw-esm.c - lf-dump: inspect a Morrowind .esm / .esp
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h (M9 U9.4).
 * Without options: the header and how many records of each type; with
 * --type, the ids of that type; with --type and --name, one record's
 * subrecords and, for the typed records, the decoded fields.
 */

#include "lf-dump.h"

#include <string.h>

/* printable text of a subrecord, or NULL when it looks binary */
static gchar *
printable(GBytes *data)
{
	gsize size;
	const guint8 *p;
	gsize i;

	p = (const guint8 *)g_bytes_get_data(data, &size);
	if (size == 0)
		return NULL;
	for (i = 0; i < size; i++) {
		if (p[i] == '\0' && i + 1 == size)
			break;
		if (p[i] < 0x20 && p[i] != '\n' && p[i] != '\r' && p[i] != '\t')
			return NULL;
	}
	return g_utf8_make_valid((const gchar *)p, (gssize)(size > 0 && p[size - 1] == '\0' ? size - 1 : size));
}

static void
print_parts(
	const LfMwPartRef *parts,
	guint              n
){
	guint i;

	for (i = 0; i < n; i++)
		g_print("  part %-16s male %s female %s\n",
		        lf_enum_to_nick(LF_TYPE_MW_PART_SLOT, (gint)parts[i].slot),
		        parts[i].male != NULL ? parts[i].male : "-",
		        parts[i].female != NULL ? parts[i].female : "-");
}

static void
print_items(
	const LfMwInventoryItem *items,
	guint                    n
){
	guint i;

	for (i = 0; i < n; i++)
		g_print("  item %d x %s\n", items[i].count, items[i].id);
}

/* the decoded view of the record types lf-mw-records.h knows */
static void
print_typed(LfMwRecord *record)
{
	const gchar *type = lf_mw_record_get_type_name(record);
	g_autoptr(GError) error = NULL;

	if (strcmp(type, "RACE") == 0) {
		g_autoptr(LfMwRace) r = lf_mw_race_new_from_record(record, &error);

		if (r != NULL)
			g_print("race: height %.2f/%.2f weight %.2f/%.2f flags 0x%x, %u spells\n",
			        (gdouble)r->height_male, (gdouble)r->height_female,
			        (gdouble)r->weight_male, (gdouble)r->weight_female, r->flags,
			        g_strv_length(r->spells));
	} else if (strcmp(type, "BODY") == 0) {
		g_autoptr(LfMwBodyPart) b = lf_mw_body_part_new_from_record(record, &error);

		if (b != NULL)
			g_print("body part: %s %s, race %s, model %s, flags 0x%x%s\n",
			        lf_enum_to_nick(LF_TYPE_MW_BODY_PART_KIND, (gint)b->kind),
			        lf_enum_to_nick(LF_TYPE_MW_BODY_PART_INDEX, (gint)b->part),
			        b->race != NULL ? b->race : "-", b->model != NULL ? b->model : "-",
			        b->flags, b->vampire ? ", vampire" : "");
	} else if (strcmp(type, "ARMO") == 0) {
		g_autoptr(LfMwArmor) a = lf_mw_armor_new_from_record(record, &error);

		if (a != NULL) {
			g_print("armour: type %d, rating %d, weight %.1f, value %d, health %d, model %s\n",
			        a->type, a->armor_rating, (gdouble)a->weight, a->value, a->health,
			        a->model != NULL ? a->model : "-");
			print_parts(a->parts, a->n_parts);
		}
	} else if (strcmp(type, "CLOT") == 0) {
		g_autoptr(LfMwClothing) c = lf_mw_clothing_new_from_record(record, &error);

		if (c != NULL) {
			g_print("clothing: type %d, weight %.1f, value %d, model %s\n", c->type,
			        (gdouble)c->weight, c->value, c->model != NULL ? c->model : "-");
			print_parts(c->parts, c->n_parts);
		}
	} else if (strcmp(type, "WEAP") == 0) {
		g_autoptr(LfMwWeapon) w = lf_mw_weapon_new_from_record(record, &error);

		if (w != NULL)
			g_print("weapon: type %d, chop %d-%d slash %d-%d thrust %d-%d, speed %.2f, "
			        "reach %.2f, weight %.1f, value %d, model %s\n", w->type, w->chop[0],
			        w->chop[1], w->slash[0], w->slash[1], w->thrust[0], w->thrust[1],
			        (gdouble)w->speed, (gdouble)w->reach, (gdouble)w->weight, w->value,
			        w->model != NULL ? w->model : "-");
	} else if (strcmp(type, "CREA") == 0) {
		g_autoptr(LfMwCreature) c = lf_mw_creature_new_from_record(record, &error);

		if (c != NULL) {
			g_print("creature: type %d, level %d, health %d, attacks %d-%d %d-%d %d-%d, "
			        "scale %.2f, model %s\n", c->type, c->level, c->health, c->attacks[0],
			        c->attacks[1], c->attacks[2], c->attacks[3], c->attacks[4],
			        c->attacks[5], (gdouble)c->scale, c->model != NULL ? c->model : "-");
			print_items(c->items, c->n_items);
		}
	} else if (strcmp(type, "NPC_") == 0) {
		g_autoptr(LfMwNpc) n = lf_mw_npc_new_from_record(record, &error);

		if (n != NULL) {
			g_print("npc: %s, race %s, class %s, head %s, hair %s, level %d%s\n",
			        lf_mw_npc_is_female(n) ? "female" : "male",
			        n->race != NULL ? n->race : "-", n->class_id != NULL ? n->class_id : "-",
			        n->head != NULL ? n->head : "-", n->hair != NULL ? n->hair : "-",
			        n->level, n->autocalc ? " (autocalculated)" : "");
			print_items(n->items, n->n_items);
		}
	}
	if (error != NULL)
		g_print("decoding failed: %s\n", error->message);
}

gint
lf_dump_cmd_mw_esm(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMwEsm) esm = NULL;
	const gchar * const *masters;
	guint i;

	esm = lf_mw_esm_new_from_file(path, &error);
	if (esm == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	if (opts->type != NULL && opts->name != NULL) {
		g_autoptr(LfMwRecord) record = lf_mw_esm_find(esm, opts->type, opts->name);

		if (record == NULL) {
			g_printerr("lf-dump: %s has no %s \"%s\"\n", path, opts->type, opts->name);
			return LF_DUMP_EXIT_ERROR;
		}
		g_print("%s \"%s\" at offset %" G_GSIZE_FORMAT ", flags 0x%x%s\n",
		        lf_mw_record_get_type_name(record), lf_mw_record_get_id(record),
		        lf_mw_record_get_offset(record), lf_mw_record_get_flags(record),
		        lf_mw_record_is_deleted(record) ? " (deleted)" : "");
		for (i = 0; i < lf_mw_record_get_subrecord_count(record); i++) {
			g_autoptr(GBytes) data = lf_mw_record_get_subrecord_data(record, i);
			g_autofree gchar *text = printable(data);

			g_print("  %s %6" G_GSIZE_FORMAT "%s%s%s\n", lf_mw_record_get_subrecord_type(record, i),
			        g_bytes_get_size(data), text != NULL ? "  \"" : "",
			        text != NULL ? text : "", text != NULL ? "\"" : "");
		}
		print_typed(record);
		return LF_DUMP_EXIT_OK;
	}

	if (opts->type != NULL) {
		g_autoptr(GPtrArray) records = lf_mw_esm_get_records_of_type(esm, opts->type);

		for (i = 0; i < records->len; i++) {
			LfMwRecord *record = (LfMwRecord *)g_ptr_array_index(records, i);

			g_print("%s\n", lf_mw_record_get_id(record) != NULL ? lf_mw_record_get_id(record) : "(no id)");
		}
		g_print("%u %s records\n", records->len, opts->type);
		return LF_DUMP_EXIT_OK;
	}

	g_print("%s: TES3 version %.2f, %s, %u records\n", path, (gdouble)lf_mw_esm_get_version(esm),
	        lf_mw_esm_get_file_type(esm) == 1 ? "master" :
	        lf_mw_esm_get_file_type(esm) == 32 ? "saved game" : "plugin",
	        lf_mw_esm_get_record_count(esm));
	g_print("author: %s\ndescription: %s\n", lf_mw_esm_get_author(esm),
	        lf_mw_esm_get_description(esm));
	masters = lf_mw_esm_get_masters(esm);
	for (i = 0; masters[i] != NULL; i++)
		g_print("master: %s\n", masters[i]);
	{
		g_auto(GStrv) types = lf_mw_esm_get_type_names(esm);

		for (i = 0; types[i] != NULL; i++)
			g_print("  %s %u\n", types[i], lf_mw_esm_count_type(esm, types[i]));
	}
	return LF_DUMP_EXIT_OK;
}
