/*
 * lf-test-m3.c - synthetic M3 game data: careers, MONSTER.BSA, FALL.EXE
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-test-m3.h.  Record layouts follow Daggerfall Unity's
 * ClassFile.cs and ItemsFile.cs (MIT).
 */

#include "lf-test-m3.h"
#include "lf-test-writer.h"

#include <string.h>

void
lf_tm_career_init(
	LfTmCareer  *career,
	const gchar *name
){
	guint i;

	memset(career, 0, sizeof(*career));
	for (i = 0; i < 3; i++) {
		career->primary_skills[i] = (guint8)i;
		career->major_skills[i] = (guint8)(3 + i);
	}
	for (i = 0; i < 6; i++)
		career->minor_skills[i] = (guint8)(6 + i);
	g_strlcpy(career->name, name, sizeof(career->name));
	career->hit_points_per_level = 8;
	career->advancement_multiplier = 0x10000;
	for (i = 0; i < 8; i++)
		career->attributes[i] = 50;
}

GBytes *
lf_tm_career_record(const LfTmCareer *career)
{
	GByteArray *b;
	guint i;

	b = g_byte_array_new();
	lf_tw_u8(b, career->resistance_flags);
	lf_tw_u8(b, career->immunity_flags);
	lf_tw_u8(b, career->low_tolerance_flags);
	lf_tw_u8(b, career->critical_weakness_flags);
	lf_tw_u16(b, career->ability_flags_and_spell_points);
	lf_tw_u8(b, career->rapid_healing);
	lf_tw_u8(b, career->regeneration);
	lf_tw_u8(b, 0);                                    /* unknown1 */
	lf_tw_u8(b, career->spell_absorption_flags);
	lf_tw_u8(b, career->attack_modifier_flags);
	lf_tw_u16(b, career->forbidden_materials);
	lf_tw_u8(b, (guint8)(career->weapon_armor_shields & 0xff));
	lf_tw_u8(b, (guint8)((career->weapon_armor_shields >> 8) & 0xff));
	lf_tw_u8(b, (guint8)((career->weapon_armor_shields >> 16) & 0xff));
	lf_tw_bytes(b, career->primary_skills, 3);
	lf_tw_bytes(b, career->major_skills, 3);
	lf_tw_bytes(b, career->minor_skills, 6);
	lf_tw_fixed(b, career->name, 16);
	lf_tw_zeros(b, 8);                                 /* unknown2 */
	lf_tw_u16(b, career->hit_points_per_level);
	lf_tw_u32(b, career->advancement_multiplier);
	for (i = 0; i < 8; i++)
		lf_tw_u16(b, career->attributes[i]);
	g_assert_cmpuint(b->len, ==, 74);
	return g_byte_array_free_to_bytes(b);
}

GBytes *
lf_tm_monster_bsa(guint n_monsters)
{
	g_autoptr(GPtrArray) names = NULL;
	g_autoptr(GPtrArray) records = NULL;
	guint i;

	names = g_ptr_array_new_with_free_func(g_free);
	records = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
	for (i = 0; i < n_monsters; i++) {
		LfTmCareer career;
		g_autofree gchar *name = NULL;

		name = g_strdup_printf("TestMonster%u", i);
		lf_tm_career_init(&career, name);
		career.hit_points_per_level = (guint16)(i + 1);
		g_ptr_array_add(names, g_strdup_printf("ENEMY%03u.CFG", i));
		g_ptr_array_add(records, lf_tm_career_record(&career));
	}
	return lf_tw_bsa_names(n_monsters, (const gchar * const *)names->pdata,
	                       (GBytes * const *)records->pdata);
}

GBytes *
lf_tm_fall_exe(void)
{
	GByteArray *b;
	guint i;

	b = g_byte_array_new();
	lf_tw_zeros(b, LF_TM_FALL_EXE_ITEMS_OFFSET);
	for (i = 0; i < 288; i++) {
		g_autofree gchar *name = NULL;

		name = g_strdup_printf("TestItem%03u", i);
		lf_tw_fixed(b, name, 24);
		lf_tw_i32(b, 4);                   /* weight, 0.25 kg units */
		lf_tw_u16(b, 100);                 /* hit points */
		lf_tw_i32(b, 0);                   /* capacity or target */
		lf_tw_i32(b, (gint32)(10 + i));    /* base price */
		lf_tw_i16(b, 0);                   /* enchantment points */
		lf_tw_u8(b, 1);                    /* rarity */
		lf_tw_u8(b, 0);                    /* variants */
		lf_tw_u8(b, 0);                    /* draw order or effect */
		lf_tw_u8(b, 0);                    /* properties */
		lf_tw_i16(b, 0);                   /* world texture */
		lf_tw_i16(b, 0);                   /* player texture */
	}
	g_assert_cmpuint(b->len, ==, LF_TM_FALL_EXE_ITEMS_OFFSET + 288 * 48);
	lf_tw_zeros(b, 256);
	return g_byte_array_free_to_bytes(b);
}

/* writes @bytes to @dir/@name; asserts success */
static void
write_bytes(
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

void
lf_tm_add_m3_data(const gchar *arena2)
{
	g_autoptr(GBytes) monsters = NULL;
	g_autoptr(GBytes) fall_exe = NULL;
	g_autofree gchar *dagger = NULL;
	guint i;

	for (i = 0; i < 19; i++) {
		LfTmCareer career;
		g_autoptr(GBytes) record = NULL;
		g_autofree gchar *file = NULL;
		g_autofree gchar *name = NULL;

		name = i == LF_TM_QUICK_CLASS_INDEX ? g_strdup(LF_TM_QUICK_CLASS)
		                                    : g_strdup_printf("TestClass%02u", i);
		lf_tm_career_init(&career, name);
		record = lf_tm_career_record(&career);
		file = g_strdup_printf("CLASS%02u.CFG", i);
		write_bytes(arena2, file, record);
	}

	monsters = lf_tm_monster_bsa(LF_TM_MONSTER_COUNT);
	write_bytes(arena2, "MONSTER.BSA", monsters);

	dagger = g_path_get_dirname(arena2);
	fall_exe = lf_tm_fall_exe();
	write_bytes(dagger, "FALL.EXE", fall_exe);
}
