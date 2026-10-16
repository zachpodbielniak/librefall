/*
 * lf-test-m5.c - synthetic M5 game data: SPELLS.STD, MAGIC.DEF
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-test-m5.h.  Layouts follow the readers' own tests
 * (test-formats-tables.c): SPELLS.STD records of 89 bytes, MAGIC.DEF
 * an i32 count and 62-byte templates.
 */

#include <librefall.h>
#include "fixtures/lf-test-m5.h"
#include "fixtures/lf-test-writer.h"
#include "fixtures/lf-test-items.h"
#include "items/lf-items-private.h"

#include <glib/gstdio.h>
#include <string.h>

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
){
	guint slot;

	/* effect types and subtypes of the three slots */
	lf_tw_u8(b, (guint8)type0);
	lf_tw_u8(b, (guint8)subtype0);
	lf_tw_u8(b, (guint8)type1);
	lf_tw_u8(b, (guint8)subtype1);
	lf_tw_u8(b, 0xff);
	lf_tw_u8(b, 0xff);
	lf_tw_u8(b, element);
	lf_tw_u8(b, range_type);
	lf_tw_u16(b, 0);          /* cost: recomputed by the game */
	lf_tw_zeros(b, 4);
	for (slot = 0; slot < 3; slot++) {   /* duration base, mod, per level */
		lf_tw_u8(b, 1);
		lf_tw_u8(b, 1);
		lf_tw_u8(b, 1);
	}
	for (slot = 0; slot < 3; slot++) {   /* chance base, mod, per level */
		lf_tw_u8(b, 10);
		lf_tw_u8(b, 5);
		lf_tw_u8(b, 1);
	}
	for (slot = 0; slot < 3; slot++) {   /* magnitude base low/high, level low/high, per */
		lf_tw_u8(b, base);
		lf_tw_u8(b, base);
		lf_tw_u8(b, plus);
		lf_tw_u8(b, plus);
		lf_tw_u8(b, 1);
	}
	lf_tw_fixed(b, name, 25);
	lf_tw_u8(b, 7);           /* icon */
	lf_tw_u8(b, index);
	lf_tw_zeros(b, 15);
}

GBytes *
lf_tm5_spells_std(void)
{
	GByteArray *b;

	b = g_byte_array_new();
	lf_tm5_spell_record(b, "Invented Spark", LF_TM5_SPELL_SPARK, 3, 2, 4, 0, -1, -1, 5, 1);
	lf_tm5_spell_record(b, "Invented Balm", LF_TM5_SPELL_BALM, 4, 0, 10, 8, -1, -1, 3, 2);
	lf_tm5_spell_record(b, "Invented Grasp", LF_TM5_SPELL_GRASP, 0, 1, 4, 0, -1, -1, 2, 0);
	/*
	 * group 45 is no classic effect (DFU's groups end at 44), so no effect
	 * unit ever implements it (8/1, the contract's first choice, is U5.2b's
	 * ElementalResistance-Frost)
	 */
	lf_tm5_spell_record(b, "Invented Mystery", LF_TM5_SPELL_UNKNOWN, 4, 0, 45, 1, -1, -1, 1, 1);
	g_assert_cmpuint(b->len, ==, LF_TM5_SPELL_COUNT * LF_SPELLS_STD_RECORD_SIZE);
	return g_byte_array_free_to_bytes(b);
}

LfSpellsStd *
lf_tm5_spells(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfSpellsStd *spells;

	bytes = lf_tm5_spells_std();
	spells = lf_spells_std_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	return spells;
}

/* one 62-byte MAGIC.DEF template with up to one enchantment */
static void
magic_template(
	GByteArray  *b,
	const gchar *name,
	guint8       type,
	guint8       group,
	guint8       group_index,
	gint8        enchantment,
	gint8        param
){
	guint i;

	lf_tw_fixed(b, name, 32);
	lf_tw_u8(b, type);
	lf_tw_u8(b, group);
	lf_tw_u8(b, group_index);
	for (i = 0; i < LF_MAGIC_ITEM_ENCHANTMENT_COUNT; i++) {
		lf_tw_u8(b, i == 0 ? (guint8)enchantment : 0xff);
		lf_tw_u8(b, i == 0 ? (guint8)param : 0xff);
	}
	lf_tw_i16(b, 20);         /* uses */
	lf_tw_i32(b, 1500);       /* value */
	lf_tw_u8(b, 2);           /* material */
}

GBytes *
lf_tm5_magic_def(void)
{
	GByteArray *b;

	b = g_byte_array_new();
	lf_tw_i32(b, LF_TM5_MAGIC_COUNT);
	magic_template(b, "Invented Ring", LF_MAGIC_ITEM_TYPE_REGULAR, 3, 0,
	               LF_ENCHANTMENT_TYPE_CAST_WHEN_USED, LF_TM5_SPELL_BALM);
	magic_template(b, "Invented Relic", LF_MAGIC_ITEM_TYPE_ARTIFACT_CLASS1, 3, 1,
	               LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT, 3);
	return g_byte_array_free_to_bytes(b);
}

static void
write_bytes(
	const gchar *arena2,
	const gchar *name,
	GBytes      *bytes
){
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	path = g_build_filename(arena2, name, NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), &error));
	g_assert_no_error(error);
}

void
lf_tm5_add_m5_data(const gchar *arena2)
{
	g_autoptr(GBytes) spells = NULL;
	g_autoptr(GBytes) magic = NULL;

	spells = lf_tm5_spells_std();
	write_bytes(arena2, "SPELLS.STD", spells);
	magic = lf_tm5_magic_def();
	write_bytes(arena2, "MAGIC.DEF", magic);
}

/* --- U5.2a/b/c (effects) blocks --- */

/* U5.2a: two effects per record where DFU's schools allow it */
GBytes *
lf_tm5a_spells_std(void)
{
	GByteArray *b;

	b = g_byte_array_new();
	lf_tm5_spell_record(b, "Invented Sap", LF_TM5A_SPELL_SAP, 4, 1, 7, 0, 1, 2, 4, 1);
	lf_tm5_spell_record(b, "Invented Vigor", LF_TM5A_SPELL_VIGOR, 4, 0, 9, 3, 3, 1, 4, 1);
	lf_tm5_spell_record(b, "Invented Unmaking", LF_TM5A_SPELL_UNMAKE, 0, 2, 5, -1, -1, -1, 4, 1);
	lf_tm5_spell_record(b, "Invented Mending", LF_TM5A_SPELL_MEND, 4, 0, 18, -1, 20, -1, 4, 1);
	lf_tm5_spell_record(b, "Invented Siphon", LF_TM5A_SPELL_SIPHON, 4, 1, 11, 8, 10, 7, 4, 1);
	g_assert_cmpuint(b->len, ==, LF_TM5A_SPELL_COUNT * LF_SPELLS_STD_RECORD_SIZE);
	return g_byte_array_free_to_bytes(b);
}

/* --- U5.3 (casting) block --- */

GBytes *
lf_tm5_casting_spells_std(void)
{
	g_autoptr(GBytes) base = NULL;
	GByteArray *b;

	base = lf_tm5_spells_std();
	b = g_byte_array_new();
	g_byte_array_append(b, (const guint8 *)g_bytes_get_data(base, NULL),
	                    (guint)g_bytes_get_size(base));
	/* element: 0 fire, 1 cold, 3 shock, 4 magic; range: 0 caster, 2 at
	 * range, 3 around caster, 4 area at range; (4, 0) Damage-Health,
	 * (10, 8) Heal-Health */
	lf_tm5_spell_record(b, "Invented Bolt", LF_TM5_SPELL_BOLT, 3, 2, 4, 0, -1, -1, 5, 1);
	lf_tm5_spell_record(b, "Invented Blast", LF_TM5_SPELL_BLAST, 0, 4, 4, 0, -1, -1, 5, 1);
	lf_tm5_spell_record(b, "Invented Nova", LF_TM5_SPELL_NOVA, 1, 3, 4, 0, -1, -1, 4, 1);
	lf_tm5_spell_record(b, "Invented Mend", LF_TM5_SPELL_MEND, 4, 0, 10, 8, -1, -1, 3, 2);
	g_assert_cmpuint(b->len, ==, LF_TM5_CASTING_SPELL_COUNT * LF_SPELLS_STD_RECORD_SIZE);
	return g_byte_array_free_to_bytes(b);
}

void
lf_tm5_casting_add_data(const gchar *arena2)
{
	g_autoptr(GBytes) spells = NULL;

	lf_tm5_add_m5_data(arena2);
	spells = lf_tm5_casting_spells_std();
	write_bytes(arena2, "SPELLS.STD", spells);
}

/* --- U5.4 (windows) block --- */

/* an IMG with a 12-byte header and a ramp of palette indices 1 .. 255
 * (index 0 is transparent in the UI) */
static GBytes *
window_img(
	gint w,
	gint h
){
	GByteArray *b;
	gint i;

	b = g_byte_array_new();
	lf_tw_img_header(b, 0, 0, (gint16)w, (gint16)h, 0, (guint16)(w * h));
	for (i = 0; i < w * h; i++)
		lf_tw_u8(b, (guint8)(1 + i % 255));
	return g_byte_array_free_to_bytes(b);
}

void
lf_tm5_add_window_art(const gchar *arena2)
{
	static const struct {
		const gchar *name;
		gint         w;
		gint         h;
	} art[] = {
		{ "ICON00I0.IMG", LF_TM5_ICON_ATLAS_W, LF_TM5_ICON_ATLAS_H },
		{ "MASK04I0.IMG", LF_TM5_MASK_W, LF_TM5_MASK_H },
		{ "MASK01I0.IMG", LF_TM5_MASK_W, LF_TM5_MASK_H },
		{ "SPBK00I0.IMG", LF_TM5_SPELLBOOK_W, LF_TM5_SPELLBOOK_H },
		{ "SPBK01I0.IMG", LF_TM5_SPELLBOOK_W, LF_TM5_SPELLBOOK_H },
		{ "PICK00I0.IMG", LF_TM5_PICKER_W, LF_TM5_PICKER_H }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(art); i++) {
		g_autoptr(GBytes) bytes = NULL;

		bytes = window_img(art[i].w, art[i].h);
		write_bytes(arena2, art[i].name, bytes);
	}
}

/* --- U5.5 (items) block --- */

LfItemTemplateTable *
lf_tm5_item_templates(gint enchantment_points)
{
	g_autoptr(GVariant) data = NULL;
	g_autoptr(GError) error = NULL;
	LfItemTemplate *templates;
	LfItemTemplateTable *table;
	guint i;

	templates = lf_ti_templates();
	for (i = 0; i < LF_TI_TEMPLATE_COUNT; i++)
		templates[i].enchantment_points = enchantment_points;
	data = lf_ti_table_data("item-groups");
	table = lf_item_template_table_new_from_data(NULL, templates, LF_TI_TEMPLATE_COUNT, data,
	                                             &error);
	g_assert_no_error(error);
	g_assert_nonnull(table);
	lf_ti_templates_free(templates);
	return table;
}

LfItem *
lf_tm5_item(
	LfItemTemplateTable *templates,
	gint                 template_index
){
	g_autoptr(GError) error = NULL;
	LfItemGroup group;
	LfItem *item;
	gint group_index;

	group = lf_item_template_table_get_group(templates, template_index, &group_index);
	g_assert_cmpint(group, !=, LF_ITEM_GROUP_NONE);
	item = lf_item_new(templates, group, group_index, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}
