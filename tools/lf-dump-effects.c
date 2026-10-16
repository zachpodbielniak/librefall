/*
 * lf-dump-effects.c - lf-dump: the effect registry and SPELLS.STD
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand (M5 contract); registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS).  Lists every built-in effect (key, classic group
 * and subgroup, school, supported components, targets, elements,
 * stations) and then converts every spell of the given SPELLS.STD (a
 * file, or an ARENA2 directory searched like the game does) the way
 * casting does, naming the effect keys each slot maps to or "-" for an
 * unimplemented slot.  --stats prints only the counts; --record N one
 * spell (a file position).
 */

#include "lf-dump.h"

/* "caster,touch" from a mask of an enum's bit values */
static gchar *
mask_nicks(
	GType type,
	guint mask
){
	g_autoptr(GEnumClass) klass = NULL;
	GString *text;
	guint i;

	klass = (GEnumClass *)g_type_class_ref(type);
	text = g_string_new(NULL);
	for (i = 0; i < klass->n_values; i++) {
		guint bit;

		bit = (guint)klass->values[i].value;
		if (bit == 0 || (mask & bit) == 0)
			continue;
		g_string_append_printf(text, "%s%s", text->len > 0 ? "," : "",
		                       klass->values[i].value_nick);
	}
	if (text->len == 0)
		g_string_append(text, "-");
	return g_string_free(text, FALSE);
}

static void
print_effects(
	LfEffectRegistry *registry,
	gboolean          stats
){
	g_auto(GStrv) keys = NULL;
	guint i;

	keys = lf_effect_registry_get_keys(registry);
	g_print("%u effects\n", lf_effect_registry_get_count(registry));
	if (stats)
		return;
	for (i = 0; keys[i] != NULL; i++) {
		g_autofree gchar *targets = NULL;
		g_autofree gchar *elements = NULL;
		g_autofree gchar *stations = NULL;
		const LfEffectProperties *props;
		guint group;
		guint subgroup;
		guint family;

		props = lf_effect_get_properties(lf_effect_registry_get_template(registry, keys[i]));
		lf_magic_reverse_classic_key(props->classic_key, &group, &subgroup, &family);
		targets = mask_nicks(LF_TYPE_EFFECT_TARGET, props->allowed_targets);
		elements = mask_nicks(LF_TYPE_EFFECT_ELEMENT, props->allowed_elements);
		stations = mask_nicks(LF_TYPE_MAGIC_STATION, props->allowed_stations);
		g_print("  %-28s classic %3u/%-3u %-12s %c%c%c  targets %s  elements %s  stations %s\n",
		        keys[i], group, subgroup,
		        props->magic_skill != LF_SKILL_NONE
		        ? lf_enum_to_nick(LF_TYPE_SKILL, (gint)props->magic_skill) : "-",
		        props->support_duration ? 'D' : '-', props->support_chance ? 'C' : '-',
		        props->support_magnitude ? 'M' : '-', targets, elements, stations);
	}
}

/* SPELLS.STD from a file or an ARENA2 directory */
static gchar *
find_spells(const gchar *path)
{
	if (g_file_test(path, G_FILE_TEST_IS_DIR))
		return lf_spells_std_find(path);
	return g_strdup(path);
}

gint
lf_dump_cmd_effects(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfEffectRegistry) registry = NULL;
	g_autoptr(LfSpellsStd) spells = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *file = NULL;
	guint mapped;
	guint i;

	registry = lf_effect_registry_new_builtin();
	print_effects(registry, opts->stats);

	file = find_spells(path);
	if (file == NULL) {
		g_printerr("lf-dump: no SPELLS.STD in %s\n", path);
		return LF_DUMP_EXIT_ERROR;
	}
	spells = lf_spells_std_new_from_file(file, &error);
	if (spells == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	lf_effect_registry_set_standard_spells(registry, spells);

	mapped = 0;
	for (i = 0; i < lf_spells_std_get_count(spells); i++) {
		const LfSpellRecord *record;
		guint slot;

		record = lf_spells_std_get_record(spells, i);
		if (lf_effect_registry_all_effects_implemented(registry, record))
			mapped++;
		if (opts->stats || (opts->record >= 0 && (guint)opts->record != i))
			continue;
		g_print("%3u  spell %3u  %-25s", i, record->index, record->name);
		for (slot = 0; slot < LF_SPELL_EFFECT_COUNT; slot++) {
			LfEffect *template;

			if (record->effects[slot].type < 0)
				continue;
			template = lf_effect_registry_get_template_for_record(registry,
			                                                     &record->effects[slot]);
			g_print("  %d/%d=%s", record->effects[slot].type, record->effects[slot].subtype,
			        template != NULL ? lf_effect_get_key(template) : "-");
		}
		g_print("\n");
	}
	g_print("%u of %u spells have an implemented effect\n", mapped,
	        lf_spells_std_get_count(spells));
	return LF_DUMP_EXIT_OK;
}
