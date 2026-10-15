/*
 * test-m3-readers.c - CLASS*.CFG / CLASSES.DAT, MONSTER.BSA and FALL.EXE
 * readers (M3 unit U3.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: every file is synthetic (tests/fixtures/lf-test-m3.*) and
 * lives in the isolated temporary directories of
 * G_TEST_OPTION_ISOLATE_DIRS.  Every failure path returns a GError in
 * the documented code; nothing crashes on malformed input.
 */

#include <librefall.h>
#include "formats/lf-items-file-private.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-writer.h"

#include <glib/gstdio.h>
#include <string.h>

/* --- helpers --- */

/* a modifiable copy of @bytes */
static GByteArray *
copy_bytes(GBytes *bytes)
{
	GByteArray *copy;

	copy = g_byte_array_new();
	g_byte_array_append(copy, (const guint8 *)g_bytes_get_data(bytes, NULL),
	                    (guint)g_bytes_get_size(bytes));
	return copy;
}

/* decodes @career's record; asserts success */
static LfCareer *
decode(const LfTmCareer *career)
{
	g_autoptr(GBytes) record = NULL;
	g_autoptr(GError) error = NULL;
	LfCareer *decoded;

	record = lf_tm_career_record(career);
	decoded = lf_career_new_from_data((const guint8 *)g_bytes_get_data(record, NULL),
	                                  g_bytes_get_size(record), &error);
	g_assert_no_error(error);
	g_assert_nonnull(decoded);
	return decoded;
}

/* decodes @career's record and asserts LF_ERROR_INVALID_DATA */
static void
assert_rejected(const LfTmCareer *career)
{
	g_autoptr(GBytes) record = NULL;
	g_autoptr(GError) error = NULL;
	LfCareer *decoded;

	record = lf_tm_career_record(career);
	decoded = lf_career_new_from_data((const guint8 *)g_bytes_get_data(record, NULL),
	                                  g_bytes_get_size(record), &error);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_null(decoded);
}

/* writes @bytes to @dir/@name */
static void
write_file(
	const gchar *dir,
	const gchar *name,
	GBytes      *bytes
){
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	path = g_build_filename(dir, name, NULL);
	g_file_set_contents(path, (const gchar *)g_bytes_get_data(bytes, NULL),
	                    (gssize)g_bytes_get_size(bytes), &error);
	g_assert_no_error(error);
}

/* a fresh directory below the isolated tmp dir */
static gchar *
make_dir(const gchar *name)
{
	gchar *path;

	path = g_build_filename(g_get_tmp_dir(), name, NULL);
	g_assert_cmpint(g_mkdir_with_parents(path, 0700), ==, 0);
	return path;
}

/* --- careers --- */

static void
test_career_decode(void)
{
	LfTmCareer raw;
	g_autoptr(LfCareer) career = NULL;
	g_autoptr(GBytes) record = NULL;
	guint i;

	lf_tm_career_init(&raw, "Fixture Knight");
	raw.resistance_flags = 0x02;             /* magic */
	raw.immunity_flags = 0x04;               /* poison */
	raw.low_tolerance_flags = 0x08;          /* fire */
	raw.critical_weakness_flags = 0x40;      /* disease */
	/* spell points x1.50 (code 12), darkness 1, light 2, acute hearing,
	 * adrenaline rush, sun damage */
	raw.ability_flags_and_spell_points = 0x0c00 | 0x0100 | 0x0080 | 0x01 | 0x04 | 0x10;
	raw.rapid_healing = 4;
	raw.regeneration = 8;
	raw.spell_absorption_flags = 2;
	raw.attack_modifier_flags = 0x01 | 0x20 | 0x80;  /* undead bonus, daedra and animal phobia */
	raw.forbidden_materials = 0x300;
	/* forbidden short blades + axes, armors chain (bit 7), shields
	 * round + tower (bits 10, 12), expert long blades (bit 17) */
	raw.weapon_armor_shields = 0x09 | (0x2u << 6) | (0xau << 9) | (0x2u << 16);
	raw.primary_skills[0] = 29;
	raw.hit_points_per_level = 18;
	raw.advancement_multiplier = 0xca00;     /* 0.7890625 -> 0.79 */
	for (i = 0; i < 8; i++)
		raw.attributes[i] = (guint16)(40 + i);
	raw.attributes[0] = 250;

	career = decode(&raw);
	record = lf_tm_career_record(&raw);

	g_assert_cmpstr(career->name, ==, "Fixture Knight");
	g_assert_cmpint(career->hit_points_per_level, ==, 18);
	g_assert_cmpfloat_with_epsilon(career->advancement_multiplier, 0.79, 1e-9);
	g_assert_cmpint(career->attributes[LF_ATTRIBUTE_STRENGTH], ==, 250);
	g_assert_cmpint(career->attributes[LF_ATTRIBUTE_LUCK], ==, 47);
	g_assert_cmpint(career->primary_skills[0], ==, LF_SKILL_LONG_BLADE);
	g_assert_cmpint(career->primary_skills[1], ==, 1);
	g_assert_cmpint(career->major_skills[2], ==, 5);
	g_assert_cmpint(career->minor_skills[5], ==, 11);
	g_assert_true(lf_career_has_skill(career, LF_SKILL_LONG_BLADE));

	g_assert_cmpint(career->tolerances[LF_RESISTANCE_PARALYSIS], ==, LF_TOLERANCE_NORMAL);
	g_assert_cmpint(career->tolerances[LF_RESISTANCE_MAGIC], ==, LF_TOLERANCE_RESISTANT);
	g_assert_cmpint(career->tolerances[LF_RESISTANCE_POISON], ==, LF_TOLERANCE_IMMUNE);
	g_assert_cmpint(career->tolerances[LF_RESISTANCE_FIRE], ==, LF_TOLERANCE_LOW_TOLERANCE);
	g_assert_cmpint(career->tolerances[LF_RESISTANCE_DISEASE], ==, LF_TOLERANCE_CRITICAL_WEAKNESS);

	g_assert_cmpuint(career->forbidden_proficiencies, ==, 0x09);
	g_assert_cmpuint(career->expert_proficiencies, ==, 0x02);
	g_assert_cmpuint(career->forbidden_armors, ==, 0x2);
	g_assert_cmpuint(career->forbidden_shields, ==, 0xa);
	g_assert_cmpuint(career->forbidden_materials, ==, 0x300);
	g_assert_cmpint(career->proficiencies[LF_PROFICIENCY_GROUP_SHORT_BLADES], ==, LF_PROFICIENCY_FORBIDDEN);
	g_assert_cmpint(career->proficiencies[LF_PROFICIENCY_GROUP_LONG_BLADES], ==, LF_PROFICIENCY_EXPERT);
	g_assert_cmpint(career->proficiencies[LF_PROFICIENCY_GROUP_HAND_TO_HAND], ==, LF_PROFICIENCY_NORMAL);
	g_assert_cmpint(career->proficiencies[LF_PROFICIENCY_GROUP_AXES], ==, LF_PROFICIENCY_FORBIDDEN);

	g_assert_cmpint(career->spell_point_multiplier, ==, 12);
	g_assert_cmpfloat(career->spell_point_multiplier_value, ==, 1.5);
	g_assert_cmpuint(career->darkness_powered_magery, ==, 1);
	g_assert_cmpuint(career->light_powered_magery, ==, 2);
	g_assert_cmpuint(career->spell_absorption, ==, 2);
	g_assert_true(career->acute_hearing);
	g_assert_false(career->athleticism);
	g_assert_true(career->adrenaline_rush);
	g_assert_false(career->no_regen_spell_points);
	g_assert_true(career->damage_from_sunlight);
	g_assert_false(career->damage_from_holy_places);
	g_assert_cmpuint(career->rapid_healing, ==, 4);
	g_assert_cmpuint(career->regeneration, ==, 8);

	g_assert_cmpint(career->undead_attack_modifier, ==, LF_ATTACK_MODIFIER_BONUS);
	g_assert_cmpint(career->daedra_attack_modifier, ==, LF_ATTACK_MODIFIER_PHOBIA);
	g_assert_cmpint(career->humanoid_attack_modifier, ==, LF_ATTACK_MODIFIER_NORMAL);
	g_assert_cmpint(career->animals_attack_modifier, ==, LF_ATTACK_MODIFIER_PHOBIA);

	/* raw keeps the record byte for byte */
	g_assert_cmpmem(career->raw, LF_CAREER_RECORD_SIZE, g_bytes_get_data(record, NULL),
	                g_bytes_get_size(record));
}

/* the remaining flag bits and the priorities DFU applies */
static void
test_career_priorities(void)
{
	LfTmCareer raw;
	g_autoptr(LfCareer) a = NULL;
	g_autoptr(LfCareer) b = NULL;

	lf_tm_career_init(&raw, "Overlap");
	/* paralysis: resistant + immune; magic: immune + low; poison:
	 * low + critical; fire: critical only */
	raw.resistance_flags = 0x01;
	raw.immunity_flags = 0x01 | 0x02;
	raw.low_tolerance_flags = 0x02 | 0x04;
	raw.critical_weakness_flags = 0x04 | 0x08;
	/* athleticism, no spell point regeneration, holy damage */
	raw.ability_flags_and_spell_points = 0x02 | 0x08 | 0x20;
	/* undead bonus and phobia at once: bonus wins */
	raw.attack_modifier_flags = 0x11 | 0x40;
	/* hand-to-hand forbidden and expert: forbidden wins */
	raw.weapon_armor_shields = 0x04 | (0x04u << 16) | (0x20u << 16);
	/* skill bytes beyond the 35 skills are no skill */
	raw.primary_skills[0] = 35;
	raw.minor_skills[3] = 255;
	a = decode(&raw);

	g_assert_cmpint(a->tolerances[LF_RESISTANCE_PARALYSIS], ==, LF_TOLERANCE_RESISTANT);
	g_assert_cmpint(a->tolerances[LF_RESISTANCE_MAGIC], ==, LF_TOLERANCE_IMMUNE);
	g_assert_cmpint(a->tolerances[LF_RESISTANCE_POISON], ==, LF_TOLERANCE_LOW_TOLERANCE);
	g_assert_cmpint(a->tolerances[LF_RESISTANCE_FIRE], ==, LF_TOLERANCE_CRITICAL_WEAKNESS);
	g_assert_true(a->athleticism);
	g_assert_true(a->no_regen_spell_points);
	g_assert_true(a->damage_from_holy_places);
	g_assert_false(a->acute_hearing);
	g_assert_cmpint(a->undead_attack_modifier, ==, LF_ATTACK_MODIFIER_BONUS);
	g_assert_cmpint(a->humanoid_attack_modifier, ==, LF_ATTACK_MODIFIER_PHOBIA);
	g_assert_cmpint(a->proficiencies[LF_PROFICIENCY_GROUP_HAND_TO_HAND], ==, LF_PROFICIENCY_FORBIDDEN);
	g_assert_cmpint(a->proficiencies[LF_PROFICIENCY_GROUP_MISSILE_WEAPONS], ==, LF_PROFICIENCY_EXPERT);
	g_assert_cmpint(a->primary_skills[0], ==, LF_SKILL_NONE);
	g_assert_cmpint(a->minor_skills[3], ==, LF_SKILL_NONE);
	g_assert_cmpuint(a->raw[16], ==, 35);
	g_assert_cmpuint(a->raw[25], ==, 255);
	g_assert_false(lf_career_has_skill(a, LF_SKILL_NONE));

	/* the advancement multiplier rounds half away from zero, like "0.00" */
	lf_tm_career_init(&raw, "Rounding");
	raw.advancement_multiplier = 0x12000;   /* 1.125 */
	b = decode(&raw);
	g_assert_cmpfloat_with_epsilon(b->advancement_multiplier, 1.13, 1e-9);
}

static void
test_career_spell_points(void)
{
	static const struct {
		guint16 code;
		gdouble value;
	} cases[] = {
		{ 0, 3.0 }, { 4, 2.0 }, { 8, 1.75 }, { 12, 1.5 }, { 16, 1.0 }, { 20, 0.5 }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		LfTmCareer raw;
		g_autoptr(LfCareer) career = NULL;

		lf_tm_career_init(&raw, "Caster");
		raw.ability_flags_and_spell_points = (guint16)(cases[i].code << 8);
		career = decode(&raw);
		g_assert_cmpint(career->spell_point_multiplier, ==, cases[i].code);
		g_assert_cmpfloat(career->spell_point_multiplier_value, ==, cases[i].value);
	}
}

static void
test_career_rejects(void)
{
	LfTmCareer raw;
	g_autoptr(GBytes) record = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfCareer) longer = NULL;
	GByteArray *extended;
	const guint8 *data;

	/* short records */
	lf_tm_career_init(&raw, "Short");
	record = lf_tm_career_record(&raw);
	data = (const guint8 *)g_bytes_get_data(record, NULL);
	g_assert_null(lf_career_new_from_data(data, LF_CAREER_RECORD_SIZE - 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_career_new_from_data(NULL, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_career_new_from_data(data, 3, NULL));

	/* longer data: only the record is read */
	extended = g_byte_array_new();
	g_byte_array_append(extended, data, LF_CAREER_RECORD_SIZE);
	lf_tw_zeros(extended, 16);
	longer = lf_career_new_from_data(extended->data, extended->len, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(longer->name, ==, "Short");
	g_byte_array_unref(extended);

	/* an empty name */
	lf_tm_career_init(&raw, "");
	assert_rejected(&raw);

	/* a control character in the name */
	lf_tm_career_init(&raw, "Bad\tName");
	assert_rejected(&raw);

	/* the two spell point codes no class uses */
	lf_tm_career_init(&raw, "Caster");
	raw.ability_flags_and_spell_points = 0x1800;
	assert_rejected(&raw);
	raw.ability_flags_and_spell_points = 0x1c00;
	assert_rejected(&raw);

	/* advancement multipliers outside 0.3 .. 3.0 */
	lf_tm_career_init(&raw, "Slow");
	raw.advancement_multiplier = 0x40000;      /* 4.0 */
	assert_rejected(&raw);
	raw.advancement_multiplier = 0x4000;       /* 0.25 */
	assert_rejected(&raw);
	raw.advancement_multiplier = 0;
	assert_rejected(&raw);
	raw.advancement_multiplier = 0x30000;      /* 3.0 exactly is allowed */
	g_clear_pointer(&longer, lf_career_unref);
	longer = decode(&raw);
	g_assert_cmpfloat(longer->advancement_multiplier, ==, 3.0);
}

/* name bytes after the first NUL are ignored (ReadCStringSkip) */
static void
test_career_name_field(void)
{
	LfTmCareer raw;
	g_autoptr(LfCareer) career = NULL;
	g_autoptr(GBytes) record = NULL;
	GByteArray *bytes;
	g_autoptr(GError) error = NULL;

	lf_tm_career_init(&raw, "Short");
	record = lf_tm_career_record(&raw);
	bytes = copy_bytes(record);
	memcpy(bytes->data + 28 + 6, "junk", 4);
	career = lf_career_new_from_data(bytes->data, bytes->len, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(career->name, ==, "Short");
	g_byte_array_unref(bytes);

	/* a full 16-byte name without NUL */
	bytes = copy_bytes(record);
	memcpy(bytes->data + 28, "SixteenCharsLong", 16);
	g_clear_pointer(&career, lf_career_unref);
	career = lf_career_new_from_data(bytes->data, bytes->len, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(career->name, ==, "SixteenCharsLong");
	g_byte_array_unref(bytes);
}

/* --- class files --- */

static void
test_class_file_bytes(void)
{
	LfTmCareer raw;
	g_autoptr(GBytes) record = NULL;
	g_autoptr(GBytes) shorter = NULL;
	g_autoptr(GBytes) longer = NULL;
	g_autoptr(LfClassFile) file = NULL;
	g_autoptr(GError) error = NULL;
	GByteArray *bytes;

	lf_tm_career_init(&raw, "Spellsword");
	record = lf_tm_career_record(&raw);
	file = lf_class_file_new_from_bytes(record, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_class_file_get_career(file)->name, ==, "Spellsword");

	/* a CLASSnn.CFG is exactly one record */
	shorter = g_bytes_new_from_bytes(record, 0, LF_CAREER_RECORD_SIZE - 1);
	g_assert_null(lf_class_file_new_from_bytes(shorter, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	bytes = copy_bytes(record);
	lf_tw_u8(bytes, 0);
	longer = g_byte_array_free_to_bytes(bytes);
	g_assert_null(lf_class_file_new_from_bytes(longer, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_class_file_files(void)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *missing = NULL;
	g_autoptr(GBytes) record = NULL;
	g_autoptr(GBytes) broken = NULL;
	g_autoptr(LfClassFile) file = NULL;
	g_autoptr(GError) error = NULL;
	LfTmCareer raw;

	dir = make_dir("class-files");
	lf_tm_career_init(&raw, "Warrior");
	record = lf_tm_career_record(&raw);
	write_file(dir, "CLASS16.CFG", record);
	path = g_build_filename(dir, "CLASS16.CFG", NULL);
	file = lf_class_file_new_from_file(path, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_class_file_get_career(file)->name, ==, "Warrior");

	missing = g_build_filename(dir, "CLASS99.CFG", NULL);
	g_assert_null(lf_class_file_new_from_file(missing, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_IO);
	g_clear_error(&error);

	/* errors name the file */
	broken = g_bytes_new_static("short", 5);
	write_file(dir, "CLASS03.CFG", broken);
	g_free(path);
	path = g_build_filename(dir, "CLASS03.CFG", NULL);
	g_assert_null(lf_class_file_new_from_file(path, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "CLASS03.CFG"));
}

static void
test_class_file_load_classes(void)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *empty = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfVfs) empty_vfs = NULL;
	g_autoptr(GPtrArray) classes = NULL;
	g_autoptr(GBytes) zero = NULL;
	g_autoptr(GBytes) broken = NULL;
	g_autoptr(GError) error = NULL;
	LfTmCareer raw;
	guint i;

	/* the full fixture: 19 classes, the quick class resolves */
	dir = make_dir("arena2-classes");
	lf_tm_add_m3_data(dir);
	vfs = lf_vfs_new(dir);
	classes = lf_class_file_load_classes(vfs, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(classes->len, ==, LF_CLASS_FILE_CLASS_COUNT);
	for (i = 0; i < classes->len; i++)
		g_assert_nonnull(g_ptr_array_index(classes, i));
	g_assert_cmpint(lf_class_file_find_class(classes, LF_TM_QUICK_CLASS), ==,
	                LF_TM_QUICK_CLASS_INDEX);
	g_assert_cmpint(lf_class_file_find_class(classes, "testclass18"), ==, 18);
	g_clear_pointer(&classes, g_ptr_array_unref);

	/* holes keep the indices; names match in any case */
	empty = make_dir("arena2-sparse");
	g_clear_object(&vfs);
	lf_tm_career_init(&raw, "Zero");
	zero = lf_tm_career_record(&raw);
	write_file(empty, "class05.cfg", zero);
	vfs = lf_vfs_new(empty);
	classes = lf_class_file_load_classes(vfs, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(classes->len, ==, LF_CLASS_FILE_CLASS_COUNT);
	for (i = 0; i < classes->len; i++) {
		if (i == 5)
			g_assert_cmpstr(((LfCareer *)g_ptr_array_index(classes, i))->name, ==, "Zero");
		else
			g_assert_null(g_ptr_array_index(classes, i));
	}
	g_assert_cmpint(lf_class_file_find_class(classes, "zero"), ==, 5);
	g_clear_pointer(&classes, g_ptr_array_unref);

	/* one malformed file fails the whole call */
	broken = g_bytes_new_static("not a career", 12);
	write_file(empty, "CLASS07.CFG", broken);
	g_assert_null(lf_class_file_load_classes(vfs, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "CLASS07.CFG"));
	g_clear_error(&error);

	/* no class file at all */
	g_free(empty);
	empty = make_dir("arena2-empty");
	empty_vfs = lf_vfs_new(empty);
	g_assert_null(lf_class_file_load_classes(empty_vfs, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_class_questionnaire(void)
{
	g_autoptr(GBytes) dat = NULL;
	g_autoptr(GBytes) shorter = NULL;
	g_autoptr(GBytes) bad = NULL;
	g_autoptr(GError) error = NULL;
	GByteArray *bytes;
	guint w;
	guint r;

	dat = lf_tm_classes_dat();
	g_assert_cmpuint(g_bytes_get_size(dat), ==, LF_CLASS_QUESTIONNAIRE_SIZE);
	g_assert_cmpint(lf_class_file_questionnaire_class(dat, 10, 0, 0, &error), ==, 0);
	g_assert_no_error(error);
	g_assert_cmpint(lf_class_file_questionnaire_class(dat, 9, 0, 1, NULL), ==, 0);
	g_assert_cmpint(lf_class_file_questionnaire_class(dat, 0, 0, 10, NULL), ==, 13);
	g_assert_cmpint(lf_class_file_questionnaire_class(dat, 0, 10, 0, NULL), ==, 2);
	/* triple 20 = (5, 5, 0) -> header byte 5 = 0xa5: the high nibble is masked */
	g_assert_cmpint(lf_class_file_questionnaire_class(dat, 5, 5, 0, NULL), ==, 5);

	/* every finished questionnaire has an answer */
	for (w = 0; w <= 10; w++) {
		for (r = 0; r + w <= 10; r++) {
			gint result;

			result = lf_class_file_questionnaire_class(dat, w, r, 10 - w - r, &error);
			g_assert_no_error(error);
			g_assert_cmpint(result, >=, 0);
			g_assert_cmpint(result, <, LF_CLASS_FILE_CLASS_COUNT);
		}
	}

	/* not a finished questionnaire */
	g_assert_cmpint(lf_class_file_questionnaire_class(dat, 3, 3, 3, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* short file */
	shorter = g_bytes_new_from_bytes(dat, 0, 100);
	g_assert_cmpint(lf_class_file_questionnaire_class(shorter, 10, 0, 0, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* a class byte beyond the classes (bytes 0 .. 3 are not masked) */
	bytes = copy_bytes(dat);
	bytes->data[0] = 0x13;
	bad = g_byte_array_free_to_bytes(bytes);
	g_assert_cmpint(lf_class_file_questionnaire_class(bad, 10, 0, 0, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* --- MONSTER.BSA --- */

static void
test_monster_file(void)
{
	g_autoptr(GBytes) bsa = NULL;
	g_autoptr(LfMonsterFile) monsters = NULL;
	g_autoptr(LfCareer) first = NULL;
	g_autoptr(LfCareer) again = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	bsa = lf_tm_monster_bsa(LF_TM_MONSTER_COUNT);
	monsters = lf_monster_file_new_from_bytes(bsa, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_monster_file_get_count(monsters), ==, LF_TM_MONSTER_COUNT);
	g_assert_nonnull(lf_monster_file_get_bsa_file(monsters));
	g_assert_cmpstr(lf_bsa_file_get_name(lf_monster_file_get_bsa_file(monsters)), ==, "MONSTER.BSA");

	for (i = 0; i < LF_TM_MONSTER_COUNT; i++) {
		g_autoptr(LfCareer) career = NULL;
		g_autofree gchar *name = NULL;

		g_assert_true(lf_monster_file_has_monster(monsters, i));
		career = lf_monster_file_get_career(monsters, i, &error);
		g_assert_no_error(error);
		name = g_strdup_printf("TestMonster%u", i);
		g_assert_cmpstr(career->name, ==, name);
		g_assert_cmpint(career->hit_points_per_level, ==, (gint)i + 1);
	}
	g_assert_false(lf_monster_file_has_monster(monsters, LF_TM_MONSTER_COUNT));
	g_assert_null(lf_monster_file_get_career(monsters, LF_TM_MONSTER_COUNT, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_monster_file_get_career(monsters, 1000, NULL));

	/* cached: the same career with another reference */
	first = lf_monster_file_get_career(monsters, 1, NULL);
	again = lf_monster_file_get_career(monsters, 1, NULL);
	g_assert_true(first == again);
}

static void
test_monster_file_rejects(void)
{
	g_autoptr(GBytes) numbers = NULL;
	g_autoptr(GBytes) anim_only = NULL;
	g_autoptr(GBytes) short_career = NULL;
	g_autoptr(GBytes) payload = NULL;
	g_autoptr(GBytes) garbage = NULL;
	g_autoptr(LfMonsterFile) monsters = NULL;
	g_autoptr(GError) error = NULL;
	guint32 ids[1] = { 1 };
	const gchar *anim_names[1] = { "ASCR0000.ANC" };
	const gchar *mixed_names[2] = { "ASCR0000.ANC", "enemy007.cfg" };
	GBytes *records[2];

	payload = g_bytes_new_static("0123456789", 10);
	records[0] = payload;
	records[1] = payload;

	/* a number directory is not MONSTER.BSA */
	numbers = lf_tw_bsa_numbers(1, ids, records);
	g_assert_null(lf_monster_file_new_from_bytes(numbers, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* no career record at all */
	anim_only = lf_tw_bsa_names(1, anim_names, records);
	g_assert_null(lf_monster_file_new_from_bytes(anim_only, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* garbage */
	garbage = g_bytes_new_static("\xff\xff\xff\xff", 4);
	g_assert_null(lf_monster_file_new_from_bytes(garbage, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* a short career (lower-case name): opens, fails on decoding, not cached */
	short_career = lf_tw_bsa_names(2, mixed_names, records);
	monsters = lf_monster_file_new_from_bytes(short_career, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_monster_file_get_count(monsters), ==, 2);
	g_assert_true(lf_monster_file_has_monster(monsters, 7));
	g_assert_null(lf_monster_file_get_career(monsters, 7, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "ENEMY007.CFG"));
	g_clear_error(&error);
	g_assert_null(lf_monster_file_get_career(monsters, 7, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_monster_file_file(void)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(LfMonsterFile) monsters = NULL;
	g_autoptr(GError) error = NULL;

	dir = make_dir("arena2-monsters");
	lf_tm_add_m3_data(dir);
	path = g_build_filename(dir, "MONSTER.BSA", NULL);
	monsters = lf_monster_file_new_from_file(path, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_monster_file_get_count(monsters), ==, LF_TM_MONSTER_COUNT);

	g_free(path);
	path = g_build_filename(dir, "NOPE.BSA", NULL);
	g_assert_null(lf_monster_file_new_from_file(path, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_IO);
}

/* --- FALL.EXE --- */

/* a FALL.EXE fixture variant through the scan only (no version table) */
static LfItemsFile *
scan_variant(
	LfTmFallExe   variant,
	GError      **error
){
	g_autoptr(GBytes) exe = NULL;

	exe = lf_tm_fall_exe_variant(variant);
	return lf_items_file_new_from_bytes_with_versions(exe, NULL, error);
}

static void
test_items_scan(void)
{
	g_autoptr(GBytes) exe = NULL;
	g_autoptr(LfItemsFile) items = NULL;
	g_autoptr(LfItemsFile) decoy = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *sha = NULL;
	const LfItemTemplate *t;
	guint i;

	exe = lf_tm_fall_exe();
	items = lf_items_file_new_from_bytes(exe, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_items_file_get_count(items), ==, LF_ITEMS_FILE_ITEM_COUNT);
	g_assert_cmpstr(lf_items_file_get_version(items), ==, LF_ITEMS_FILE_VERSION_SCANNED);
	g_assert_cmpint(lf_items_file_get_offset(items), ==, LF_TM_FALL_EXE_ITEMS_OFFSET);
	sha = g_compute_checksum_for_bytes(G_CHECKSUM_SHA256, exe);
	g_assert_cmpstr(lf_items_file_get_sha256(items), ==, sha);
	g_assert_null(lf_items_file_get_template(items, LF_ITEMS_FILE_ITEM_COUNT));

	for (i = 0; i < LF_ITEMS_FILE_ITEM_COUNT; i++) {
		t = lf_items_file_get_template(items, i);
		g_assert_nonnull(t);
		g_assert_cmpint(t->index, ==, (gint)i);
		if (i == 0) {
			g_assert_cmpstr(t->name, ==, LF_TM_FALL_EXE_SIGNATURE);
		} else {
			g_autofree gchar *name = NULL;

			name = g_strdup_printf("TestItem%03u", i);
			g_assert_cmpstr(t->name, ==, name);
		}
		g_assert_cmpfloat(t->base_weight, ==, 1.0);
		g_assert_cmpint(t->hit_points, ==, 100);
		g_assert_cmpint(t->base_price, ==, 10 + (gint)i);
		g_assert_cmpint(t->rarity, ==, 1);
		g_assert_cmpint(t->is_one_handed, ==, i % 2 == 0);
		g_assert_false(t->is_blunt_weapon);
		g_assert_cmpint(t->world_texture_archive, ==, 200);
		g_assert_cmpint(t->world_texture_record, ==, (gint)(i % 128));
		g_assert_cmpint(t->player_texture_archive, ==, (gint)(i / 128));
		g_assert_cmpint(t->player_texture_record, ==, (gint)(i % 128));
		g_assert_cmpint(t->file_offset, ==, LF_TM_FALL_EXE_ITEMS_OFFSET + (gint64)i * 48);
	}

	/* stray signature strings that start no table change nothing */
	decoy = scan_variant(LF_TM_FALL_EXE_DECOY, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_items_file_get_offset(decoy), ==, LF_TM_FALL_EXE_ITEMS_OFFSET);
}

static void
test_items_unknown(void)
{
	static const LfTmFallExe variants[] = {
		LF_TM_FALL_EXE_NO_TABLE, LF_TM_FALL_EXE_BROKEN_RECORD,
		LF_TM_FALL_EXE_TRUNCATED, LF_TM_FALL_EXE_TWO_TABLES
	};
	g_autoptr(GBytes) empty = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	for (i = 0; i < G_N_ELEMENTS(variants); i++) {
		g_assert_null(scan_variant(variants[i], &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_UNKNOWN_VERSION);
		if (variants[i] == LF_TM_FALL_EXE_TWO_TABLES)
			g_assert_nonnull(strstr(error->message, "several"));
		g_clear_error(&error);
	}
	empty = g_bytes_new_static("", 0);
	g_assert_null(lf_items_file_new_from_bytes(empty, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNKNOWN_VERSION);
}

/* one version table row as the YAML loader would produce it */
static GVariant *
version_row(
	const gchar *name,
	gint64       size,
	const gchar *sha256,
	gint64       offset
){
	GVariantBuilder row;

	g_variant_builder_init(&row, G_VARIANT_TYPE_VARDICT);
	if (name != NULL)
		g_variant_builder_add(&row, "{sv}", "name", g_variant_new_string(name));
	g_variant_builder_add(&row, "{sv}", "size", g_variant_new_int64(size));
	if (sha256 != NULL)
		g_variant_builder_add(&row, "{sv}", "sha256", g_variant_new_string(sha256));
	g_variant_builder_add(&row, "{sv}", "offset", g_variant_new_int64(offset));
	return g_variant_builder_end(&row);
}

/* `av` of @n rows (floating) */
static GVariant *
version_list(
	GVariant **rows,
	guint      n
){
	GVariantBuilder list;
	guint i;

	g_variant_builder_init(&list, G_VARIANT_TYPE("av"));
	for (i = 0; i < n; i++)
		g_variant_builder_add(&list, "v", rows[i]);
	return g_variant_builder_end(&list);
}

static void
test_items_version_table(void)
{
	g_autoptr(GBytes) good = NULL;
	g_autoptr(GBytes) unsigned_exe = NULL;
	g_autoptr(GVariant) versions = NULL;
	g_autoptr(GVariant) wrong_offset = NULL;
	g_autoptr(GVariant) other = NULL;
	g_autoptr(GVariant) plain = NULL;
	g_autoptr(LfItemsFile) items = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *sha = NULL;
	g_autofree gchar *sha_upper = NULL;
	g_autofree gchar *sha_good = NULL;
	GByteArray *bytes;
	GVariant *rows[3];
	gint64 size;

	/* record 0 renamed: the scan cannot find it, only the table can */
	good = lf_tm_fall_exe();
	bytes = copy_bytes(good);
	memcpy(bytes->data + LF_TM_FALL_EXE_ITEMS_OFFSET, "Gem\0", 4);
	unsigned_exe = g_byte_array_free_to_bytes(bytes);
	size = (gint64)g_bytes_get_size(unsigned_exe);
	sha = g_compute_checksum_for_bytes(G_CHECKSUM_SHA256, unsigned_exe);
	sha_upper = g_ascii_strup(sha, -1);

	g_assert_null(lf_items_file_new_from_bytes_with_versions(unsigned_exe, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNKNOWN_VERSION);
	g_clear_error(&error);

	/* incomplete rows are skipped; the digest compares in any case */
	rows[0] = version_row(NULL, size, sha, LF_TM_FALL_EXE_ITEMS_OFFSET);
	rows[1] = version_row("test-other", size + 1, sha, 0);
	rows[2] = version_row("test-1.0", size, sha_upper, LF_TM_FALL_EXE_ITEMS_OFFSET);
	versions = g_variant_ref_sink(version_list(rows, 3));
	items = lf_items_file_new_from_bytes_with_versions(unsigned_exe, versions, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_items_file_get_version(items), ==, "test-1.0");
	g_assert_cmpint(lf_items_file_get_offset(items), ==, LF_TM_FALL_EXE_ITEMS_OFFSET);
	g_assert_cmpstr(lf_items_file_get_template(items, 0)->name, ==, "Gem");
	g_assert_cmpuint(lf_items_file_get_count(items), ==, LF_ITEMS_FILE_ITEM_COUNT);
	g_clear_object(&items);

	/* a known file whose table does not validate is damaged, not unknown */
	rows[0] = version_row("test-1.0", size, sha, 0);
	wrong_offset = g_variant_ref_sink(version_list(rows, 1));
	g_assert_null(lf_items_file_new_from_bytes_with_versions(unsigned_exe, wrong_offset, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "test-1.0"));
	g_clear_error(&error);

	/* a table without the file's row falls back to the scan */
	rows[0] = version_row("test-other", size, "00", LF_TM_FALL_EXE_ITEMS_OFFSET);
	other = g_variant_ref_sink(version_list(rows, 1));
	items = lf_items_file_new_from_bytes_with_versions(good, other, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_items_file_get_version(items), ==, LF_ITEMS_FILE_VERSION_SCANNED);
	g_clear_object(&items);

	/* aa{sv} works as well as av; a non-list is ignored */
	sha_good = g_compute_checksum_for_bytes(G_CHECKSUM_SHA256, good);
	{
		GVariantBuilder list;

		g_variant_builder_init(&list, G_VARIANT_TYPE("aa{sv}"));
		g_variant_builder_add_value(&list, version_row("test-plain",
		                            (gint64)g_bytes_get_size(good), sha_good,
		                            LF_TM_FALL_EXE_ITEMS_OFFSET));
		plain = g_variant_ref_sink(g_variant_builder_end(&list));
	}
	items = lf_items_file_new_from_bytes_with_versions(good, plain, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_items_file_get_version(items), ==, "test-plain");
	g_clear_object(&items);
	{
		g_autoptr(GVariant) not_a_list = NULL;

		not_a_list = g_variant_ref_sink(g_variant_new_string("versions"));
		items = lf_items_file_new_from_bytes_with_versions(good, not_a_list, &error);
		g_assert_no_error(error);
		g_assert_cmpstr(lf_items_file_get_version(items), ==, LF_ITEMS_FILE_VERSION_SCANNED);
	}
}

/* the built-in table, once LfTables loads data/tables (U3.2) */
static void
test_items_builtin_table(void)
{
	LfTables *tables;
	g_autoptr(GVariant) versions = NULL;
	g_autoptr(GVariant) list = NULL;
	gsize i;

	tables = lf_tables_get_default();
	g_assert_true(lf_tables_has_table(tables, "fall-exe-versions"));
	g_assert_nonnull(lf_tables_get_provenance(tables, "fall-exe-versions"));
	versions = lf_tables_lookup(tables, "fall-exe-versions", "versions");
	g_assert_nonnull(versions);
	list = g_variant_is_of_type(versions, G_VARIANT_TYPE_VARIANT)
	       ? g_variant_get_variant(versions) : g_variant_ref(versions);
	g_assert_cmpuint(g_variant_n_children(list), >=, 2);
	for (i = 0; i < g_variant_n_children(list); i++) {
		g_autoptr(GVariant) child = NULL;
		g_autoptr(GVariant) row = NULL;
		g_autoptr(GVariant) size = NULL;
		g_autoptr(GVariant) offset = NULL;
		const gchar *digest;

		child = g_variant_get_child_value(list, i);
		row = g_variant_is_of_type(child, G_VARIANT_TYPE_VARIANT)
		      ? g_variant_get_variant(child) : g_variant_ref(child);
		g_assert_true(g_variant_is_of_type(row, G_VARIANT_TYPE_VARDICT));
		g_assert_true(g_variant_lookup(row, "name", "&s", NULL));
		g_assert_true(g_variant_lookup(row, "sha256", "&s", &digest));
		g_assert_cmpuint(strlen(digest), ==, 64);
		size = g_variant_lookup_value(row, "size", NULL);
		offset = g_variant_lookup_value(row, "offset", NULL);
		g_assert_nonnull(size);
		g_assert_nonnull(offset);
	}
}

/* every per-record check, each on record 10 of an otherwise good table */
static void
test_items_validation(void)
{
	static const struct {
		gsize        field;   /* offset inside the record */
		gsize        length;
		const guint8 bytes[4];
		const gchar *what;
	} cases[] = {
		{ 0, 1, { 0x07 }, "control character" },
		{ 0, 1, { 0x00 }, "empty name" },
		{ 20, 4, { 'x', 'x', 'x', 'x' }, "bytes after" },
		{ 24, 4, { 0xff, 0xff, 0xff, 0xff }, "weight" },              /* -1 */
		{ 24, 4, { 0x80, 0x84, 0x1e, 0x00 }, "weight" },              /* 2,000,000 */
		{ 30, 4, { 0xff, 0xff, 0xff, 0xff }, "capacity" },
		{ 34, 4, { 0xff, 0xff, 0xff, 0xff }, "price" },
		{ 38, 2, { 0xff, 0xff }, "enchantment" },
		{ 43, 1, { 0x20 }, "property" },
		{ 46, 2, { 0xff, 0xff }, "inventory texture" },
	};
	g_autoptr(GBytes) good = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	good = lf_tm_fall_exe();
	g_assert_true(lf_items_file_validate_table(g_bytes_get_data(good, NULL),
	                                           g_bytes_get_size(good),
	                                           LF_TM_FALL_EXE_ITEMS_OFFSET, TRUE, &error));
	g_assert_no_error(error);

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		GByteArray *bytes;
		gsize at;

		bytes = copy_bytes(good);
		at = LF_TM_FALL_EXE_ITEMS_OFFSET + 10 * LF_ITEMS_FILE_RECORD_SIZE + cases[i].field;
		memcpy(bytes->data + at, cases[i].bytes, cases[i].length);
		g_assert_false(lf_items_file_validate_table(bytes->data, bytes->len,
		                                            LF_TM_FALL_EXE_ITEMS_OFFSET, FALSE, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_assert_nonnull(strstr(error->message, "record 10"));
		g_assert_nonnull(strstr(error->message, cases[i].what));
		g_clear_error(&error);
		g_byte_array_unref(bytes);
	}

	/* a 24-byte name without NUL */
	{
		GByteArray *bytes;

		bytes = copy_bytes(good);
		memset(bytes->data + LF_TM_FALL_EXE_ITEMS_OFFSET + 10 * 48, 'A', 24);
		g_assert_false(lf_items_file_validate_table(bytes->data, bytes->len,
		                                            LF_TM_FALL_EXE_ITEMS_OFFSET, FALSE, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_byte_array_unref(bytes);
	}

	/* offsets that leave no room, and the signature condition */
	g_assert_false(lf_items_file_validate_table(g_bytes_get_data(good, NULL),
	                                            g_bytes_get_size(good), -1, FALSE, NULL));
	g_assert_false(lf_items_file_validate_table(g_bytes_get_data(good, NULL),
	                                            g_bytes_get_size(good),
	                                            (gint64)g_bytes_get_size(good) + 1, FALSE, NULL));
	g_assert_false(lf_items_file_validate_table(g_bytes_get_data(good, NULL),
	                                            g_bytes_get_size(good), 300, FALSE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_items_file_validate_table(g_bytes_get_data(good, NULL),
	                                            g_bytes_get_size(good),
	                                            LF_TM_FALL_EXE_ITEMS_OFFSET + 48, TRUE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* DFU's arithmetic shift of a negative world texture field */
static void
test_items_texture_split(void)
{
	g_autoptr(GBytes) good = NULL;
	g_autoptr(GBytes) patched = NULL;
	g_autoptr(LfItemsFile) items = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItemTemplate) copy = NULL;
	const LfItemTemplate *t;
	GByteArray *bytes;

	good = lf_tm_fall_exe();
	bytes = copy_bytes(good);
	lf_tw_patch_u16(bytes, LF_TM_FALL_EXE_ITEMS_OFFSET + 5 * 48 + 44, (guint16)(gint16)-132);
	/* properties: blunt, liquid, ingredient */
	bytes->data[LF_TM_FALL_EXE_ITEMS_OFFSET + 5 * 48 + 43] = 0x10 | 0x08 | 0x01;
	patched = g_byte_array_free_to_bytes(bytes);
	items = lf_items_file_new_from_bytes_with_versions(patched, NULL, &error);
	g_assert_no_error(error);
	t = lf_items_file_get_template(items, 5);
	g_assert_cmpint(t->world_texture_archive, ==, -2);
	g_assert_cmpint(t->world_texture_record, ==, 124);
	g_assert_true(t->is_blunt_weapon);
	g_assert_true(t->is_liquid);
	g_assert_true(t->is_ingredient);
	g_assert_false(t->is_one_handed);
	g_assert_cmpuint(t->properties, ==, 0x19);

	/* the boxed copy is deep */
	copy = (LfItemTemplate *)g_boxed_copy(LF_TYPE_ITEM_TEMPLATE, t);
	g_assert_true(copy->name != t->name);
	g_assert_cmpstr(copy->name, ==, t->name);
	g_assert_cmpint(copy->world_texture_archive, ==, -2);
}

static void
test_items_find(void)
{
	g_autofree gchar *dagger = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *found = NULL;
	g_autofree gchar *inside = NULL;
	g_autofree gchar *beside = NULL;
	g_autofree gchar *missing = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(GBytes) exe = NULL;
	g_autoptr(LfItemsFile) items = NULL;
	g_autoptr(GError) error = NULL;

	dagger = make_dir("find/DAGGER");
	arena2 = g_build_filename(dagger, "ARENA2", NULL);
	g_assert_cmpint(g_mkdir_with_parents(arena2, 0700), ==, 0);
	vfs = lf_vfs_new(arena2);

	/* nothing yet; a directory named FALL.EXE is not the file */
	g_assert_null(lf_items_file_find(vfs));
	found = g_build_filename(dagger, "FALL.EXE", NULL);
	g_assert_cmpint(g_mkdir(found, 0700), ==, 0);
	g_assert_null(lf_items_file_find(vfs));
	g_assert_cmpint(g_rmdir(found), ==, 0);
	g_clear_pointer(&found, g_free);

	/* inside ARENA2 */
	exe = lf_tm_fall_exe();
	write_file(arena2, "Fall.Exe", exe);
	inside = g_build_filename(arena2, "Fall.Exe", NULL);
	found = lf_items_file_find(vfs);
	g_assert_cmpstr(found, ==, inside);
	g_clear_pointer(&found, g_free);

	/* beside ARENA2 wins */
	write_file(dagger, "fall.exe", exe);
	beside = g_build_filename(dagger, "fall.exe", NULL);
	found = lf_items_file_find(vfs);
	g_assert_cmpstr(found, ==, beside);

	items = lf_items_file_new_from_file(found, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_items_file_get_count(items), ==, LF_ITEMS_FILE_ITEM_COUNT);

	missing = g_build_filename(dagger, "NOPE.EXE", NULL);
	g_assert_null(lf_items_file_new_from_file(missing, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_IO);
}

/* --- the session loads all three --- */

static void
test_session_loads_data(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	GPtrArray *classes;
	LfMonsterFile *monsters;
	LfItemsFile *items;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	session = lf_ts_world_new_session(&world);

	classes = lf_session_get_classes(session);
	g_assert_nonnull(classes);
	g_assert_cmpuint(classes->len, ==, LF_CLASS_FILE_CLASS_COUNT);
	g_assert_cmpint(lf_class_file_find_class(classes, LF_TM_QUICK_CLASS), ==,
	                LF_TM_QUICK_CLASS_INDEX);
	monsters = lf_session_get_monsters(session);
	g_assert_nonnull(monsters);
	g_assert_true(lf_monster_file_has_monster(monsters, 0));
	items = lf_session_get_items_file(session);
	g_assert_nonnull(items);
	g_assert_cmpuint(lf_items_file_get_count(items), ==, LF_ITEMS_FILE_ITEM_COUNT);
	g_assert_cmpstr(lf_items_file_get_version(items), ==, LF_ITEMS_FILE_VERSION_SCANNED);

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/m3-readers/career/decode", test_career_decode);
	g_test_add_func("/m3-readers/career/priorities", test_career_priorities);
	g_test_add_func("/m3-readers/career/spell-points", test_career_spell_points);
	g_test_add_func("/m3-readers/career/rejects", test_career_rejects);
	g_test_add_func("/m3-readers/career/name-field", test_career_name_field);
	g_test_add_func("/m3-readers/class/bytes", test_class_file_bytes);
	g_test_add_func("/m3-readers/class/files", test_class_file_files);
	g_test_add_func("/m3-readers/class/load-classes", test_class_file_load_classes);
	g_test_add_func("/m3-readers/class/questionnaire", test_class_questionnaire);
	g_test_add_func("/m3-readers/monster/archive", test_monster_file);
	g_test_add_func("/m3-readers/monster/rejects", test_monster_file_rejects);
	g_test_add_func("/m3-readers/monster/file", test_monster_file_file);
	g_test_add_func("/m3-readers/items/scan", test_items_scan);
	g_test_add_func("/m3-readers/items/unknown", test_items_unknown);
	g_test_add_func("/m3-readers/items/version-table", test_items_version_table);
	g_test_add_func("/m3-readers/items/builtin-table", test_items_builtin_table);
	g_test_add_func("/m3-readers/items/validation", test_items_validation);
	g_test_add_func("/m3-readers/items/texture-split", test_items_texture_split);
	g_test_add_func("/m3-readers/items/find", test_items_find);
	g_test_add_func("/m3-readers/session/loads-data", test_session_loads_data);

	return g_test_run();
}
