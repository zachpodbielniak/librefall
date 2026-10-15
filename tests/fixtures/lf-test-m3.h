/*
 * lf-test-m3.h - synthetic M3 game data: careers, MONSTER.BSA, FALL.EXE
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0) fixture skeleton.  The career writer is exact (the
 * 74-byte record of Daggerfall Unity's ClassFile); the FALL.EXE writer
 * lays out a plausible item table and is refined by U3.1, which owns
 * this fixture after the contract (other units only call it).  Names
 * are synthetic: no Bethesda text.
 */

#ifndef LF_TEST_M3_H
#define LF_TEST_M3_H

#include <glib.h>

G_BEGIN_DECLS

/* the synthetic class that stands in for start.quick-class */
#define LF_TM_QUICK_CLASS       "Spellsword"
#define LF_TM_QUICK_CLASS_INDEX (1)

/* monsters of lf_tm_monster_bsa(): ENEMY000.CFG .. */
#define LF_TM_MONSTER_COUNT (3)

/* where lf_tm_fall_exe() places the item table */
#define LF_TM_FALL_EXE_ITEMS_OFFSET (4096)

/*
 * LfTmCareer:
 * The fields of one career record, raw as on disk.
 */
typedef struct {
	guint8  resistance_flags;
	guint8  immunity_flags;
	guint8  low_tolerance_flags;
	guint8  critical_weakness_flags;
	guint16 ability_flags_and_spell_points;
	guint8  rapid_healing;
	guint8  regeneration;
	guint8  spell_absorption_flags;
	guint8  attack_modifier_flags;
	guint16 forbidden_materials;
	guint32 weapon_armor_shields;     /* 24 bits */
	guint8  primary_skills[3];
	guint8  major_skills[3];
	guint8  minor_skills[6];
	gchar   name[16];
	guint16 hit_points_per_level;
	guint32 advancement_multiplier;   /* raw fixed point */
	guint16 attributes[8];
} LfTmCareer;

/* defaults: every attribute 50, skills 0..11, 8 hp per level, raw
 * advancement multiplier 0x10000, name @name */
void
lf_tm_career_init(
	LfTmCareer  *career,
	const gchar *name
);

/* the 74-byte record */
GBytes *
lf_tm_career_record(const LfTmCareer *career);

/* a name-directory MONSTER.BSA with ENEMY000.CFG .. ENEMY00<n-1>.CFG
 * ("TestMonster0" ..; monster i has i + 1 hit point dice) */
GBytes *
lf_tm_monster_bsa(guint n_monsters);

/*
 * lf_tm_fall_exe:
 * A fake FALL.EXE: LF_TM_FALL_EXE_ITEMS_OFFSET filler bytes, 288 item
 * records of 48 bytes ("TestItem000" .., weight 4 quarter-kilograms,
 * 100 hit points, price 10 + index, world/player textures 0) and 256
 * bytes of trailing filler.  U3.1 adjusts the records so the signature
 * scan and the structural validation accept them.
 */
GBytes *
lf_tm_fall_exe(void);

/*
 * lf_tm_add_m3_data:
 * Writes CLASS00.CFG .. CLASS18.CFG (class LF_TM_QUICK_CLASS_INDEX named
 * LF_TM_QUICK_CLASS, the others "TestClassNN"), MONSTER.BSA with
 * LF_TM_MONSTER_COUNT monsters into @arena2 and FALL.EXE into its parent
 * directory.
 */
void
lf_tm_add_m3_data(const gchar *arena2);

G_END_DECLS

#endif /* LF_TEST_M3_H */
