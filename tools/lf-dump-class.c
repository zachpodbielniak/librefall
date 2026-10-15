/*
 * lf-dump-class.c - lf-dump class: CLASSnn.CFG careers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS).  FILE is a CLASSnn.CFG (every field is printed) or
 * an ARENA2 directory: one line per class, plus the CLASSES.DAT
 * questionnaire table when present; --record N details class N.  Also
 * defines the career printers of lf-dump-career.h.
 */

#include "lf-dump-career.h"

/* the nicks of the skills of @skills (LF_SKILL_NONE skipped), comma separated */
static gchar *
skill_list(
	const LfSkill *skills,
	guint          count
){
	GString *text;
	guint i;

	text = g_string_new(NULL);
	for (i = 0; i < count; i++) {
		if (skills[i] == LF_SKILL_NONE)
			continue;
		g_string_append_printf(text, "%s%s", text->len > 0 ? ", " : "",
		                       lf_enum_to_nick(LF_TYPE_SKILL, (gint)skills[i]));
	}
	if (text->len == 0)
		g_string_append(text, "-");
	return g_string_free(text, FALSE);
}

void
lf_dump_print_career_line(
	const gchar    *label,
	const LfCareer *career
){
	guint i;

	g_print("%-14s %-18s hp/level %3d  adv %.2f  attrs", label, career->name,
	        career->hit_points_per_level, career->advancement_multiplier);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		g_print(" %3d", career->attributes[i]);
	g_print("\n");
}

void
lf_dump_print_career(const LfCareer *career)
{
	g_autofree gchar *primary = NULL;
	g_autofree gchar *major = NULL;
	g_autofree gchar *minor = NULL;
	static const gchar *const groups[] = { "undead", "daedra", "humanoid", "animals" };
	const LfAttackModifier modifiers[4] = {
		career->undead_attack_modifier, career->daedra_attack_modifier,
		career->humanoid_attack_modifier, career->animals_attack_modifier
	};
	guint i;

	primary = skill_list(career->primary_skills, 3);
	major = skill_list(career->major_skills, 3);
	minor = skill_list(career->minor_skills, 6);

	g_print("name:                   %s\n", career->name);
	g_print("hit points per level:   %d\n", career->hit_points_per_level);
	g_print("advancement multiplier: %.2f\n", career->advancement_multiplier);
	g_print("attributes:            ");
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		g_print(" %s %d", lf_enum_to_nick(LF_TYPE_ATTRIBUTE, (gint)i), career->attributes[i]);
	g_print("\n");
	g_print("primary skills:         %s\n", primary);
	g_print("major skills:           %s\n", major);
	g_print("minor skills:           %s\n", minor);
	g_print("tolerances:            ");
	for (i = 0; i < 7; i++)
		g_print(" %s=%s", lf_enum_to_nick(LF_TYPE_RESISTANCE, (gint)i),
		        lf_enum_to_nick(LF_TYPE_TOLERANCE, (gint)career->tolerances[i]));
	g_print("\n");
	g_print("proficiencies:         ");
	for (i = 0; i < 6; i++)
		g_print(" %s=%s", lf_enum_to_nick(LF_TYPE_PROFICIENCY_GROUP, (gint)i),
		        lf_enum_to_nick(LF_TYPE_PROFICIENCY, (gint)career->proficiencies[i]));
	g_print("\n");
	g_print("attack modifiers:      ");
	for (i = 0; i < 4; i++)
		g_print(" %s=%s", groups[i],
		        lf_enum_to_nick(LF_TYPE_ATTACK_MODIFIER, (gint)modifiers[i]));
	g_print("\n");
	g_print("forbidden:              materials 0x%03x shields 0x%x armors 0x%x\n",
	        career->forbidden_materials, career->forbidden_shields, career->forbidden_armors);
	g_print("spell points:           x%.2f (code %d), absorption 0x%x, %s\n",
	        career->spell_point_multiplier_value, career->spell_point_multiplier,
	        career->spell_absorption,
	        career->no_regen_spell_points ? "no regeneration" : "regenerating");
	g_print("magery:                 darkness 0x%x light 0x%x\n",
	        career->darkness_powered_magery, career->light_powered_magery);
	g_print("talents:                acute-hearing %s athleticism %s adrenaline-rush %s\n",
	        career->acute_hearing ? "yes" : "no", career->athleticism ? "yes" : "no",
	        career->adrenaline_rush ? "yes" : "no");
	g_print("healing:                regeneration 0x%x rapid-healing 0x%x\n",
	        career->regeneration, career->rapid_healing);
	g_print("damage from:            sunlight %s holy-places %s\n",
	        career->damage_from_sunlight ? "yes" : "no",
	        career->damage_from_holy_places ? "yes" : "no");
	g_print("raw:                   ");
	for (i = 0; i < LF_CAREER_RECORD_SIZE; i++)
		g_print("%s%02x", i % 16 == 0 && i > 0 ? "\n                        " : " ",
		        (guint)career->raw[i]);
	g_print("\n");
}

/* the CLASSES.DAT result of every answer split, when the file exists */
static void
print_questionnaire(
	LfVfs     *vfs,
	GPtrArray *classes
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	guint warrior;
	guint rogue;

	bytes = lf_vfs_map_arena2(vfs, "CLASSES.DAT", NULL);
	if (bytes == NULL)
		return;
	g_print("\nCLASSES.DAT (warrior/rogue/mage answers -> class):\n");
	for (warrior = 0; warrior <= 10; warrior++) {
		for (rogue = 0; rogue + warrior <= 10; rogue++) {
			const LfCareer *career;
			gint result;

			result = lf_class_file_questionnaire_class(bytes, warrior, rogue,
			                                           10 - warrior - rogue, &error);
			if (result < 0) {
				g_print("  %2u/%2u/%2u -> %s\n", warrior, rogue, 10 - warrior - rogue,
				        error->message);
				g_clear_error(&error);
				continue;
			}
			career = (guint)result < classes->len
			         ? (const LfCareer *)g_ptr_array_index(classes, (guint)result) : NULL;
			g_print("  %2u/%2u/%2u -> %2d %s\n", warrior, rogue, 10 - warrior - rogue,
			        result, career != NULL ? career->name : "?");
		}
	}
}

/* lf-dump class DIR: every class of an ARENA2 directory */
static gint
dump_directory(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(GPtrArray) classes = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	vfs = lf_vfs_new(path);
	classes = lf_class_file_load_classes(vfs, &error);
	if (classes == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	if (opts->record >= 0) {
		const LfCareer *career;

		career = (guint)opts->record < classes->len
		         ? (const LfCareer *)g_ptr_array_index(classes, (guint)opts->record) : NULL;
		if (career == NULL) {
			g_printerr("lf-dump: no class %d in %s\n", opts->record, path);
			return LF_DUMP_EXIT_ERROR;
		}
		lf_dump_print_career(career);
		return LF_DUMP_EXIT_OK;
	}

	g_print("%s: classes (attributes: str int wil agi end per spd luc)\n", path);
	for (i = 0; i < classes->len; i++) {
		const LfCareer *career;
		g_autofree gchar *label = NULL;

		career = (const LfCareer *)g_ptr_array_index(classes, i);
		label = g_strdup_printf("CLASS%02u.CFG", i);
		if (career == NULL)
			g_print("%-14s (missing)\n", label);
		else
			lf_dump_print_career_line(label, career);
	}
	print_questionnaire(vfs, classes);
	return LF_DUMP_EXIT_OK;
}

gint
lf_dump_cmd_class(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfClassFile) file = NULL;
	g_autoptr(GError) error = NULL;

	if (g_file_test(path, G_FILE_TEST_IS_DIR))
		return dump_directory(opts, path);

	file = lf_class_file_new_from_file(path, &error);
	if (file == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	lf_dump_print_career(lf_class_file_get_career(file));
	return LF_DUMP_EXIT_OK;
}
