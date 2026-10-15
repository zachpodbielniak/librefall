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

/* the name of item record 0: the signature LfItemsFile's scan looks for */
#define LF_TM_FALL_EXE_SIGNATURE "Ruby"

/*
 * lf_tm_fall_exe:
 * A fake FALL.EXE: LF_TM_FALL_EXE_ITEMS_OFFSET zero bytes, 288 item
 * records of 48 bytes and 256 bytes of trailing zeros.  Record 0 is
 * named LF_TM_FALL_EXE_SIGNATURE, record i > 0 "TestItemNNN"; every
 * record weighs 4 quarter-kilograms (1 kg), has 100 hit points, price
 * 10 + i, rarity 1, the one-handed property on even records, world
 * texture archive 200 record i % 128, inventory texture archive i / 128
 * record i % 128.  It passes LfItemsFile's signature scan with version
 * LF_ITEMS_FILE_VERSION_SCANNED.
 */
GBytes *
lf_tm_fall_exe(void);

/* variants of lf_tm_fall_exe() for the reader's failure paths */
typedef enum {
	LF_TM_FALL_EXE_GOOD,           /* = lf_tm_fall_exe() */
	LF_TM_FALL_EXE_DECOY,          /* + stray signature strings in the filler */
	LF_TM_FALL_EXE_NO_TABLE,       /* the table is zeros: no candidate */
	LF_TM_FALL_EXE_BROKEN_RECORD,  /* record 200 has a negative price */
	LF_TM_FALL_EXE_TRUNCATED,      /* the file ends after 100 records */
	LF_TM_FALL_EXE_TWO_TABLES      /* a second valid table: ambiguous */
} LfTmFallExe;

GBytes *
lf_tm_fall_exe_variant(LfTmFallExe variant);

/*
 * lf_tm_classes_dat:
 * A synthetic CLASSES.DAT: header byte n is class n for n < 16 and
 * classes 2 and 1 for n = 16, 17 (bytes 4 .. 17 carry 0xa0 in the high
 * nibble, which readers must mask), then the 66 answer triples (warrior,
 * rogue, mage) in the order warrior = 10 .. 0, rogue = 0 .. 10 -
 * warrior.  Triple t uses header byte t / 4: (10, 0, 0) is triple 0
 * (class 0), (0, 0, 10) triple 55 (class 13), (0, 10, 0) the last
 * triple, 65 (header byte 16: class 2).
 */
GBytes *
lf_tm_classes_dat(void);

/*
 * lf_tm_add_m3_data:
 * Writes CLASS00.CFG .. CLASS18.CFG (class LF_TM_QUICK_CLASS_INDEX named
 * LF_TM_QUICK_CLASS, the others "TestClassNN"), CLASSES.DAT
 * (lf_tm_classes_dat()), MONSTER.BSA with
 * LF_TM_MONSTER_COUNT monsters into @arena2 and FALL.EXE into its parent
 * directory.
 */
void
lf_tm_add_m3_data(const gchar *arena2);

G_END_DECLS

#endif /* LF_TEST_M3_H */
