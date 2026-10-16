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
#define LF_TM5_SPELL_UNKNOWN  (44)  /* only an effect no unit implements (45/1) */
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

/* U5.2a: SPELLS.STD records using the Destruction and Restoration classic
 * keys (ids of lf_tm5a_spells_std(); magnitude 4-4 + 1-1 per 1) */
#define LF_TM5A_SPELL_SAP     (30)  /* Drain-Strength 7/0 + ContinuousDamage-SpellPoints 1/2, touch, magic */
#define LF_TM5A_SPELL_VIGOR   (31)  /* Fortify-Agility 9/3 + Cure-Poison 3/1, caster, magic */
#define LF_TM5A_SPELL_UNMAKE  (32)  /* Disintegrate 5/- at range, fire */
#define LF_TM5A_SPELL_MEND    (33)  /* Regenerate 18/- + SpellAbsorption 20/-, caster, magic */
#define LF_TM5A_SPELL_SIPHON  (34)  /* Transfer-Health 11/8 + Heal-Luck 10/7, touch, magic */
#define LF_TM5A_SPELL_COUNT   (5)

/* SPELLS.STD with the LF_TM5A_SPELL_* records */
GBytes *
lf_tm5a_spells_std(void);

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

/* the art of lf_tm5_add_window_art(): sizes of the synthetic images */
#define LF_TM5_ICON_ATLAS_W   (320)   /* ICON00I0.IMG: 20 icons of 16 per row */
#define LF_TM5_ICON_ATLAS_H   (48)    /* three rows: 60 icons (classic: 69) */
#define LF_TM5_MASK_W         (40)    /* MASK04I0.IMG, MASK01I0.IMG */
#define LF_TM5_MASK_H         (80)
#define LF_TM5_SPELLBOOK_W    (259)   /* SPBK00I0.IMG, SPBK01I0.IMG */
#define LF_TM5_SPELLBOOK_H    (164)
#define LF_TM5_PICKER_W       (190)   /* PICK00I0.IMG */
#define LF_TM5_PICKER_H       (125)

/*
 * lf_tm5_add_window_art:
 * Writes small synthetic IMG files (a 12-byte header and a pixel ramp,
 * no game art) for the magic windows: ICON00I0.IMG with three rows of
 * spell icons, MASK04I0.IMG and MASK01I0.IMG (target and element
 * icons), SPBK00I0.IMG / SPBK01I0.IMG (the spellbook) and PICK00I0.IMG
 * (the list picker).
 */
void
lf_tm5_add_window_art(const gchar *arena2);

/* --- U5.5 (items) block --- */

/* item template indices the U5.5 tests use (FALL.EXE numbering) */
#define LF_TM5_TEMPLATE_RING      (135)  /* jewellery group index 2, ring slots */
#define LF_TM5_TEMPLATE_BOTTLE    (83)   /* useless items 1 group index 1: potions */
/* the "healing" recipe's ingredients (data/tables/potion-recipes.yaml) */
#define LF_TM5_INGREDIENT_ELIXIR  (62)
#define LF_TM5_INGREDIENT_BERRIES (16)
#define LF_TM5_INGREDIENT_MERCURY (65)
#define LF_TM5_INGREDIENT_TROLL   (42)

/*
 * lf_tm5_item_templates:
 * A template table over lf_ti_templates() and item-groups.yaml whose
 * templates all carry @enchantment_points (the item maker's capacity).
 */
LfItemTemplateTable *
lf_tm5_item_templates(gint enchantment_points);

/* a new item of FALL.EXE template @template_index (asserts) */
LfItem *
lf_tm5_item(
	LfItemTemplateTable *templates,
	gint                 template_index
);

G_END_DECLS

#endif /* LF_TEST_M5_H */
