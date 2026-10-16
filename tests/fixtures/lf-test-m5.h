/*
 * lf-test-m5.h - synthetic M5 game data: SPELLS.STD, MAGIC.DEF
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0) fixture skeleton, shared by the M5 units.  Every
 * writer produces a small file the readers accept (tested in
 * tests/test-m5-contract.c); units extend the writers they need in their
 * own block below.  All names are invented: no Bethesda text.
 */

#ifndef LF_TEST_M5_H
#define LF_TEST_M5_H

#include <librefall.h>

G_BEGIN_DECLS

/* the spells of lf_tm5_spells_std() (ids; the Spellsword's starting set
 * is 8, 44, 37: 8 converts, 44 has only an unimplemented effect, 37 is
 * absent) */
#define LF_TM5_SPELL_SPARK    (8)   /* shock Damage-Health 5-5 + 1-1 per 1, at range */
#define LF_TM5_SPELL_BALM     (97)  /* Heal-Health 3-3 + 2-2 per 1 on the caster */
#define LF_TM5_SPELL_GRASP    (20)  /* fire Damage-Health 2-2 + 0-0 per 1, by touch */
#define LF_TM5_SPELL_UNKNOWN  (44)  /* only an unimplemented effect (8/1) */
#define LF_TM5_SPELL_COUNT    (4)

/* the templates of lf_tm5_magic_def() */
#define LF_TM5_MAGIC_RING     (0)   /* regular; cast when used: spell 97 */
#define LF_TM5_MAGIC_RELIC    (1)   /* artifact class 1; special artifact effect 3 */
#define LF_TM5_MAGIC_COUNT    (2)

/*
 * lf_tm5_spell_record:
 * Appends one 89-byte SPELLS.STD record: @name, @index, element and
 * range type (classic numbers), and up to two effect slots (type -1 for
 * an unused slot; subtype -1 for none) with the given magnitude
 * (base low = base high = @base, per-level low = high = @plus, per 1
 * level), duration 1 + 1 per 1 and chance 10 + 5 per 1.
 */
void
lf_tm5_spell_record(
	GByteArray  *b,
	const gchar *name,
	guint8       index,
	guint8       element,
	guint8       range_type,
	gint8        type0,
	gint8        subtype0,
	gint8        type1,
	gint8        subtype1,
	guint8       base,
	guint8       plus
);

/* SPELLS.STD with the LF_TM5_SPELL_* records */
GBytes *
lf_tm5_spells_std(void);

/* lf_tm5_spells_std() through the reader (asserts) */
LfSpellsStd *
lf_tm5_spells(void);

/* MAGIC.DEF with the LF_TM5_MAGIC_* templates */
GBytes *
lf_tm5_magic_def(void);

/*
 * lf_tm5_add_m5_data:
 * Writes SPELLS.STD and MAGIC.DEF into @arena2 (call lf_tm_add_m3_data()
 * too for the classes and items).
 */
void
lf_tm5_add_m5_data(const gchar *arena2);

/* --- U5.2a/b/c (effects) blocks --- */

/* --- U5.3 (casting) block --- */

/* the spells lf_tm5_casting_spells_std() adds to the base four: the
 * imp's list (7, 10, 29, 44; data/tables/enemy-spells.yaml) and an area
 * around caster spell */
#define LF_TM5_SPELL_BOLT   (7)   /* shock Damage-Health 5-5 + 1-1 per 1, single at range */
#define LF_TM5_SPELL_BLAST  (10)  /* fire Damage-Health 5-5 + 1-1 per 1, area at range */
#define LF_TM5_SPELL_NOVA   (16)  /* cold Damage-Health 4-4 + 1-1 per 1, area around caster */
#define LF_TM5_SPELL_MEND   (29)  /* magic Heal-Health 3-3 + 2-2 per 1 on the caster */
#define LF_TM5_CASTING_SPELL_COUNT (LF_TM5_SPELL_COUNT + 4)

/* SPELLS.STD: lf_tm5_spells_std()'s records and the four above */
GBytes *
lf_tm5_casting_spells_std(void);

/* lf_tm5_add_m5_data() with lf_tm5_casting_spells_std() as SPELLS.STD */
void
lf_tm5_casting_add_data(const gchar *arena2);

/* --- U5.4 (windows) block --- */

/* --- U5.5 (items) block --- */

G_END_DECLS

#endif /* LF_TEST_M5_H */
