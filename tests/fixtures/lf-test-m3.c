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
	/* stored as bytes a, b, c; the value is (a << 16) | (c << 8) | b */
	lf_tw_u8(b, (guint8)((career->weapon_armor_shields >> 16) & 0xff));
	lf_tw_u8(b, (guint8)(career->weapon_armor_shields & 0xff));
	lf_tw_u8(b, (guint8)((career->weapon_armor_shields >> 8) & 0xff));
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

/* one 48-byte item record (DFU DFItem layout) */
static void
write_item(
	GByteArray  *b,
	const gchar *name,
	guint        index
){
	lf_tw_fixed(b, name, 24);
	lf_tw_i32(b, 4);                       /* weight, 0.25 kg units */
	lf_tw_u16(b, 100);                     /* hit points */
	lf_tw_i32(b, 0);                       /* capacity or target */
	lf_tw_i32(b, (gint32)(10 + index));    /* base price */
	lf_tw_i16(b, 0);                       /* enchantment points */
	lf_tw_u8(b, 1);                        /* rarity */
	lf_tw_u8(b, 0);                        /* variants */
	lf_tw_u8(b, 0);                        /* draw order or effect */
	lf_tw_u8(b, (guint8)(index % 2 == 0 ? 0x04 : 0x00)); /* one-handed */
	lf_tw_i16(b, (gint16)((200 << 7) | (index % 128)));  /* world texture */
	lf_tw_i16(b, (gint16)((index / 128) << 7 | (index % 128))); /* player texture */
}

/* the 288 records of one table; record 0 carries the scan signature */
static void
write_item_table(GByteArray *b)
{
	guint i;

	for (i = 0; i < 288; i++) {
		g_autofree gchar *name = NULL;

		name = i == 0 ? g_strdup(LF_TM_FALL_EXE_SIGNATURE)
		              : g_strdup_printf("TestItem%03u", i);
		write_item(b, name, i);
	}
}

GBytes *
lf_tm_fall_exe_variant(LfTmFallExe variant)
{
	GByteArray *b;
	gsize second;

	b = g_byte_array_new();
	lf_tw_zeros(b, LF_TM_FALL_EXE_ITEMS_OFFSET);
	if (variant == LF_TM_FALL_EXE_DECOY) {
		/* a stray signature string in the filler that starts no table */
		memcpy(b->data + 64, LF_TM_FALL_EXE_SIGNATURE, sizeof(LF_TM_FALL_EXE_SIGNATURE));
		memcpy(b->data + 1024, LF_TM_FALL_EXE_SIGNATURE " gem", sizeof(LF_TM_FALL_EXE_SIGNATURE " gem"));
	}
	if (variant != LF_TM_FALL_EXE_NO_TABLE)
		write_item_table(b);
	else
		lf_tw_zeros(b, 288 * 48);
	g_assert_cmpuint(b->len, ==, LF_TM_FALL_EXE_ITEMS_OFFSET + 288 * 48);
	lf_tw_zeros(b, 256);

	switch (variant) {
	case LF_TM_FALL_EXE_BROKEN_RECORD:
		/* record 200 gets a negative price: the only candidate fails */
		lf_tw_patch_u32(b, LF_TM_FALL_EXE_ITEMS_OFFSET + 200 * 48 + 34, 0xffffffffu);
		break;
	case LF_TM_FALL_EXE_TRUNCATED:
		/* the table runs past the end of the file */
		g_byte_array_set_size(b, LF_TM_FALL_EXE_ITEMS_OFFSET + 100 * 48);
		break;
	case LF_TM_FALL_EXE_TWO_TABLES:
		/* a second complete table after the first: ambiguous */
		second = b->len;
		write_item_table(b);
		g_assert_cmpuint(b->len, ==, second + 288 * 48);
		break;
	case LF_TM_FALL_EXE_GOOD:
	case LF_TM_FALL_EXE_DECOY:
	case LF_TM_FALL_EXE_NO_TABLE:
	default:
		break;
	}
	return g_byte_array_free_to_bytes(b);
}

GBytes *
lf_tm_fall_exe(void)
{
	return lf_tm_fall_exe_variant(LF_TM_FALL_EXE_GOOD);
}

GBytes *
lf_tm_classes_dat(void)
{
	GByteArray *b;
	guint i;
	guint w;
	guint r;

	b = g_byte_array_new();
	/*
	 * header byte n names class n for n < 16; bytes 4 .. 17 carry 0xa0 in
	 * the high nibble, which readers mask, so bytes 16 and 17 (only the
	 * low nibble counts) name classes 2 and 1
	 */
	for (i = 0; i < 18; i++) {
		guint class_index;

		class_index = i < 16 ? i : 18 - i;
		lf_tw_u8(b, (guint8)(i > 3 ? (0xa0 | class_index) : class_index));
	}
	/* every split of 10 answers: warrior 10 .. 0, then rogue 0 .. rest */
	for (w = 0; w <= 10; w++) {
		for (r = 0; r <= w; r++) {
			lf_tw_u8(b, (guint8)(10 - w));     /* warrior */
			lf_tw_u8(b, (guint8)r);            /* rogue */
			lf_tw_u8(b, (guint8)(w - r));      /* mage */
		}
	}
	g_assert_cmpuint(b->len, ==, 216);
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
	g_autoptr(GBytes) classes_dat = NULL;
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

	classes_dat = lf_tm_classes_dat();
	write_bytes(arena2, "CLASSES.DAT", classes_dat);

	monsters = lf_tm_monster_bsa(LF_TM_MONSTER_COUNT);
	write_bytes(arena2, "MONSTER.BSA", monsters);

	dagger = g_path_get_dirname(arena2);
	fall_exe = lf_tm_fall_exe();
	write_bytes(dagger, "FALL.EXE", fall_exe);
}
