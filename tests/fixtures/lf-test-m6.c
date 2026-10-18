/*
 * lf-test-m6.c - synthetic M6 game data: FACTION.TXT
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-test-m6.h.  The FACTION.TXT layout follows the reader's own
 * test (test-formats-tables.c).
 */

#include <librefall.h>
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-writer.h"
#include "fixtures/lf-test-maps.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m4.h"
#include "fixtures/lf-test-m4.h"
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-maps.h"
#include "fixtures/lf-test-writer.h"
#include "fixtures/lf-test-writer.h"
#include "fixtures/lf-test-writer.h"

#include <string.h>

/* invented factions; ids and fields chosen for the M6 rules */
static const gchar faction_text[] =
	"; invented factions for the M6 fixture\r\n"
	";\r\n"
	"\r\n"
	"#201\r\n"
	"\tname: Realm of Fixtures\r\n"
	"\ttype: 7\r\n"
	"\tregion: 1\r\n"
	"\tsgroup: 0\r\n"
	"\tggroup: 15\r\n"
	"\r\n"
	"\t#202\r\n"
	"\t\tname: Guild of Swords\r\n"
	"\t\ttype: 2\r\n"
	"\t\tsgroup: 7\r\n"
	"\t\tggroup: 11\r\n"
	"\t\tenemy: 207\r\n"
	"\t\tflat: 182 3\r\n"
	"\t#203\r\n"
	"\t\tname: Guild of Sparks\r\n"
	"\t\ttype: 2\r\n"
	"\t\tsgroup: 7\r\n"
	"\t\tggroup: 10\r\n"
	"\t\tflat: 182 4\r\n"
	"\t#204\r\n"
	"\t\tname: Temple of Testing\r\n"
	"\t\ttype: 9\r\n"
	"\t\trep: 5\r\n"
	"\t\tsgroup: 7\r\n"
	"\t\tggroup: 17\r\n"
	"\t#205\r\n"
	"\t\tname: Merchants of Mock\r\n"
	"\t\ttype: 12\r\n"
	"\t\tsgroup: 1\r\n"
	"\t\tggroup: 4\r\n"
	"\t#206\r\n"
	"\t\tname: Lord Fixture\r\n"
	"\t\ttype: 4\r\n"
	"\t\tsgroup: 3\r\n"
	"\t\tggroup: 15\r\n"
	"\t\tally: 201\r\n"
	"\t#207\r\n"
	"\t\tname: Shadows of Stubs\r\n"
	"\t\ttype: 13\r\n"
	"\t\tsgroup: 4\r\n"
	"\t\tggroup: 4\r\n"
	"\t\tenemy: 202\r\n";

GBytes *
lf_tm6_faction_txt(void)
{
	return g_bytes_new_static(faction_text, strlen(faction_text));
}

void
lf_tm6_add_m6_data(const gchar *arena2)
{
	g_autoptr(GBytes) factions = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	factions = lf_tm6_faction_txt();
	path = g_build_filename(arena2, "FACTION.TXT", NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)g_bytes_get_data(factions, NULL),
	                                  (gssize)g_bytes_get_size(factions), &error));
	g_assert_no_error(error);
}

/* --- U6.2 (society) block --- */

/* invented factions for the guild rules; ids as the real data's */
static const gchar society_text[] =
	"; invented factions for the U6.2 fixture\r\n"
	"\r\n"
	"#4\r\n"
	"\tname: Prince of Hunts\r\n"
	"\ttype: 0\r\n"
	"\trep: 0\r\n"
	"#9\r\n"
	"\tname: Prince of Jests\r\n"
	"\ttype: 0\r\n"
	"#21\r\n"
	"\tname: Deity of Tests\r\n"
	"\ttype: 1\r\n"
	"\tsgroup: 6\r\n"
	"\tggroup: -1\r\n"
	"\t#82\r\n"
	"\t\tname: Order of Testing\r\n"
	"\t\ttype: 9\r\n"
	"\t\tsgroup: 7\r\n"
	"\t\tggroup: 17\r\n"
	"\t\t#241\r\n"
	"\t\t\tname: Teachers of Tests\r\n"
	"\t\t\ttype: 3\r\n"
	"\t\t\tggroup: 17\r\n"
	"#450\r\n"
	"\tname: Generic Shrine\r\n"
	"\ttype: 2\r\n"
	"\tggroup: 17\r\n"
	"\t#813\r\n"
	"\t\tname: Shrine Healers\r\n"
	"\t\ttype: 3\r\n"
	"\t\tggroup: 17\r\n"
	"#844\r\n"
	"\tname: Generic Order\r\n"
	"\ttype: 2\r\n"
	"\tggroup: 17\r\n"
	"\t#845\r\n"
	"\t\tname: Order Smiths\r\n"
	"\t\ttype: 3\r\n"
	"\t\tggroup: 17\r\n"
	"#201\r\n"
	"\tname: Realm of Fixtures\r\n"
	"\ttype: 7\r\n"
	"\tregion: 1\r\n"
	"\tpower: 50\r\n"
	"\tggroup: 15\r\n"
	"\t#368\r\n"
	"\t\tname: Knights of Tests\r\n"
	"\t\ttype: 2\r\n"
	"\t\tregion: 1\r\n"
	"\t\tsgroup: 7\r\n"
	"\t\tggroup: 9\r\n"
	"\t#419\r\n"
	"\t\tname: Coven of Moss\r\n"
	"\t\ttype: 8\r\n"
	"\t\tggroup: 22\r\n"
	"\t\trep: 10\r\n"
	"\t#420\r\n"
	"\t\tname: Coven of Ash\r\n"
	"\t\ttype: 8\r\n"
	"\t\tggroup: 22\r\n"
	"\t\trep: 20\r\n"
	"#41\r\n"
	"\tname: Guild of Blades\r\n"
	"\ttype: 2\r\n"
	"\tsgroup: 0\r\n"
	"\tggroup: 11\r\n"
	"\tpower: 40\r\n"
	"\tally: 40\r\n"
	"\tenemy: 42\r\n"
	"\t#849\r\n"
	"\t\tname: Blade Trainers\r\n"
	"\t\ttype: 3\r\n"
	"\t\tggroup: 23\r\n"
	"\t#851\r\n"
	"\t\tname: Blade Questers\r\n"
	"\t\ttype: 3\r\n"
	"\t\tggroup: 23\r\n"
	"#40\r\n"
	"\tname: Guild of Sparks\r\n"
	"\ttype: 2\r\n"
	"\tsgroup: 2\r\n"
	"\tggroup: 10\r\n"
	"\tpower: 60\r\n"
	"\t#63\r\n"
	"\t\tname: Spark Questers\r\n"
	"\t\ttype: 3\r\n"
	"\t\tggroup: 10\r\n"
	"\t#62\r\n"
	"\t\tname: Spark Travellers\r\n"
	"\t\ttype: 3\r\n"
	"\t\tggroup: 10\r\n"
	"#42\r\n"
	"\tname: Guild of Shadows\r\n"
	"\ttype: 2\r\n"
	"\tsgroup: 4\r\n"
	"\tggroup: 4\r\n"
	"\tenemy: 41\r\n"
	"#108\r\n"
	"\tname: Brotherhood of Night\r\n"
	"\ttype: 2\r\n"
	"\tsgroup: 4\r\n"
	"\tggroup: 3\r\n"
	"#510\r\n"
	"\tname: Shopkeepers\r\n"
	"\ttype: 2\r\n"
	"\tsgroup: 1\r\n"
	"\tggroup: 11\r\n"
	/* M6 integration: the people of region 0 (FACTION.TXT counts from 1;
	 * merchants, who hand out work) */
	"#600\r\n"
	"\tname: People of the Docks\r\n"
	"\ttype: 15\r\n"
	"\tregion: 1\r\n"
	"\tsgroup: 1\r\n"
	"\tggroup: -1\r\n";

GBytes *
lf_tm6_society_faction_txt(void)
{
	return g_bytes_new_static(society_text, strlen(society_text));
}

/* one TEXT.RSC record */
typedef struct {
	guint16  id;
	GString *text;
} SocietyRecord;

static gint
society_record_compare(
	gconstpointer a,
	gconstpointer b
){
	return (gint)((const SocietyRecord *)a)->id - (gint)((const SocietyRecord *)b)->id;
}

static void
society_record(
	GArray      *records,
	guint16      id,
	const gchar *text
){
	SocietyRecord record;

	record.id = id;
	record.text = g_string_new(text);
	g_array_append_val(records, record);
}

GBytes *
lf_tm6_society_text_rsc(void)
{
	g_autoptr(GArray) records = NULL;
	GByteArray *b;
	guint32 offset;
	guint i;

	records = g_array_new(FALSE, FALSE, sizeof(SocietyRecord));
	society_record(records, 8, "Invented: training costs %a gold.\xfd");
	society_record(records, 30, "Invented: you are healthy.");
	society_record(records, 260, "Invented: a cure for %a gold.");
	society_record(records, 261, "Invented: a fair cure for %a gold.");
	society_record(records, 262, "Invented: a dear cure for %a gold.");
	society_record(records, 350, "Invented: you are healed.");
	society_record(records, 402, "Invented: the spymaster waits.");
	society_record(records, 460, "Invented: no house yet.");
	society_record(records, 461, "Invented: no more armor.");
	society_record(records, 462, "Invented: a house is yours.");
	society_record(records, 463, "Invented: choose your armor.");
	society_record(records, 480, "Invented: no prince today.");
	society_record(records, 481, "Invented: call %dae for %a gold?");
	society_record(records, 482, "Invented: the prince remembers.");
	society_record(records, 484, "Invented: the prince stays away.");
	society_record(records, 667, "Invented: you are demoted.");
	society_record(records, 668, "Invented: you are expelled.");
	society_record(records, LF_TM6S_TEXT_ELIGIBLE, "Invented: %fon will take you.\xfd" "Join?");
	society_record(records, LF_TM6S_TEXT_WELCOME, "Invented: welcome, %lev.");
	society_record(records, LF_TM6S_TEXT_PROMOTION, "Invented: you are now %lev.");
	society_record(records, 679, "Invented: your reputation is poor.");
	society_record(records, 680, "Invented: your skills are poor.");
	society_record(records, 702, "Invented: too generous.");
	society_record(records, 703, "Invented: thank you.");
	society_record(records, 3100, "Invented: rank too low A.\xff" "Invented: rank too low B.");
	society_record(records, 4022, "Invented: too skilled.");
	society_record(records, 4023, "Invented: too soon.");
	society_record(records, 5221, "Invented: you trained.");
	/* M6 integration: the faction politics' news (spoken and signs) */
	society_record(records, 1400, "Invented: %fx1 and %fx2 are allies.");
	society_record(records, 1401, "Invented: %fx1 and %fx2 quarrel.");
	society_record(records, 1402, "Invented: %fx1 and %fx2 part ways.");
	society_record(records, 1403, "Invented: %fx1 and %fx2 made peace.");
	society_record(records, 1480, "Invented: %fx1 has a new ruler.");
	society_record(records, 1481, "Invented sign: %fx1 allies with %fx2.");
	society_record(records, 1482, "Invented sign: %fx1 opposes %fx2.");
	g_array_sort(records, society_record_compare);

	b = g_byte_array_new();
	lf_tw_u16(b, (guint16)((records->len + 1) * 6));
	offset = 2 + (records->len + 1) * 6;
	for (i = 0; i < records->len; i++) {
		SocietyRecord *record;

		record = &g_array_index(records, SocietyRecord, i);
		lf_tw_u16(b, record->id);
		lf_tw_u32(b, offset);
		offset += (guint32)record->text->len + 1;
	}
	lf_tw_u16(b, 0xffff);
	lf_tw_u32(b, 0);
	for (i = 0; i < records->len; i++) {
		SocietyRecord *record;

		record = &g_array_index(records, SocietyRecord, i);
		lf_tw_bytes(b, record->text->str, record->text->len);
		lf_tw_u8(b, 0xfe);
		g_string_free(record->text, TRUE);
	}
	return g_byte_array_free_to_bytes(b);
}

/* the 1.07.213 variant checks: [ordinal, length] */
static const gint society_checks[][2] = {
	{ 445, 4 }, { 461, 5 }, { 582, 10 }, { 583, 13 }, { 584, 10 }, { 585, 16 }
};

/* the lengths before ordinal 0 (buildings.yaml name-pool fingerprint) */
static const gint society_fingerprint[] = { 9, 11, 10, 12, 3, 12, 7, 15, 3, 3, 3, 3, 3, 3, 3, 3 };

gchar *
lf_tm6_society_pool_word(gint ordinal)
{
	GString *word;
	guint i;

	/* the fingerprint run */
	if (ordinal < 0 && ordinal >= -(gint)G_N_ELEMENTS(society_fingerprint))
		return g_strnfill((gsize)society_fingerprint[ordinal +
		                  (gint)G_N_ELEMENTS(society_fingerprint)], 'f');
	word = ordinal < 0 ? g_string_new("Wm") : g_string_new("W");
	g_string_append_printf(word, "%d", ABS(ordinal));
	for (i = 0; i < G_N_ELEMENTS(society_checks); i++) {
		if (society_checks[i][0] == ordinal) {
			while ((gint)word->len < society_checks[i][1])
				g_string_append_c(word, 'x');
		}
	}
	return g_string_free(word, FALSE);
}

GBytes *
lf_tm6_society_name_pool(void)
{
	GByteArray *b;
	gint ordinal;

	b = g_byte_array_new();
	lf_tw_u8(b, 0);
	for (ordinal = -400; ordinal < 1000; ordinal++) {
		g_autofree gchar *word = NULL;

		word = lf_tm6_society_pool_word(ordinal);
		lf_tw_bytes(b, word, strlen(word));
		lf_tw_u8(b, 0);
	}
	return g_byte_array_free_to_bytes(b);
}

void
lf_tm6_add_society_data(const gchar *arena2)
{
	g_autoptr(GBytes) factions = NULL;
	g_autoptr(GBytes) text = NULL;
	g_autoptr(GBytes) namegen = NULL;
	g_autoptr(GBytes) exe = NULL;
	g_autoptr(GBytes) pool = NULL;
	g_autoptr(GByteArray) joined = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *parent = NULL;
	g_autofree gchar *path = NULL;

	factions = lf_tm6_society_faction_txt();
	text = lf_tm6_society_text_rsc();
	namegen = lf_tm4_namegen();
	path = g_build_filename(arena2, "FACTION.TXT", NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)g_bytes_get_data(factions, NULL),
	                                  (gssize)g_bytes_get_size(factions), &error));
	g_clear_pointer(&path, g_free);
	path = g_build_filename(arena2, "TEXT.RSC", NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)g_bytes_get_data(text, NULL),
	                                  (gssize)g_bytes_get_size(text), &error));
	g_clear_pointer(&path, g_free);
	path = g_build_filename(arena2, "NAMEGEN.DAT", NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)g_bytes_get_data(namegen, NULL),
	                                  (gssize)g_bytes_get_size(namegen), &error));

	/* FALL.EXE: the item table, then the name pool */
	exe = lf_tm_fall_exe();
	pool = lf_tm6_society_name_pool();
	joined = g_byte_array_new();
	g_byte_array_append(joined, g_bytes_get_data(exe, NULL), (guint)g_bytes_get_size(exe));
	g_byte_array_append(joined, g_bytes_get_data(pool, NULL), (guint)g_bytes_get_size(pool));
	parent = g_path_get_dirname(arena2);
	g_clear_pointer(&path, g_free);
	path = g_build_filename(parent, "FALL.EXE", NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)joined->data, (gssize)joined->len,
	                                  &error));
	g_assert_no_error(error);
}

/* the town: building type, block data faction, other name */
typedef struct {
	guint8       type;
	guint16      faction;
	const gchar *other_name;
} SocietyBuilding;

static const SocietyBuilding society_town[3][4] = {
	{ { 15, 0, NULL }, { 17, 0, NULL }, { 9, 0, NULL }, { 18, 42, NULL } },
	{ { 14, 0, NULL }, { 11, 0, NULL }, { 3, 0, NULL }, { 16, 0, NULL } },
	{ { 11, 0, "KRAVE01.HS2" }, { 1, 0, NULL }, { 0, 0, NULL }, { 23, 0, NULL } }
};

/* the named buildings of MAPS.BSA: seed, faction, type, quality */
static const guint16 society_named[][4] = {
	{ 500, 0, 15, 12 },
	{ 777, 205, 9, 8 },
	{ 0, 21, 14, 10 },
	{ 0, 41, 11, 15 },
	{ 3, 0, 3, 11 },
	{ 1, 0, 16, 20 },
	{ 0, 40, 11, 9 }
};

/* one RMB block with four buildings of society_town[@column] */
static GBytes *
society_rmb(guint column)
{
	GByteArray *b;
	gsize sizes;
	guint i;

	b = g_byte_array_new();
	lf_tw_u8(b, 4);     /* buildings */
	lf_tw_u8(b, 0);     /* misc models */
	lf_tw_u8(b, 0);     /* misc flats */
	for (i = 0; i < 32; i++) {
		lf_tw_u32(b, 0);
		lf_tw_u32(b, 0);
		lf_tw_i32(b, i < 4 ? 1000 + 500 * (gint32)i : 0);
		lf_tw_i32(b, i < 4 ? 2000 : 0);
		lf_tw_i32(b, 0);
	}
	/* building data: seed, service, 4 unknowns, faction, sector, location, type, quality */
	for (i = 0; i < 32; i++) {
		lf_tw_u16(b, (guint16)(i < 4 ? 9000 + column * 10 + i : 0));
		lf_tw_u32(b, 0);
		lf_tw_u16(b, 0);
		lf_tw_u16(b, 0);
		lf_tw_u32(b, 0);
		lf_tw_u32(b, 0);
		lf_tw_u16(b, i < 4 ? society_town[column][i].faction : 0);
		lf_tw_i16(b, 0);
		lf_tw_u16(b, 0);
		lf_tw_u8(b, i < 4 ? society_town[column][i].type : 0);
		lf_tw_u8(b, i < 4 ? 5 : 0);
	}
	lf_tw_zeros(b, 32 * 4);    /* section 2 */
	sizes = b->len;
	lf_tw_zeros(b, 32 * 4);    /* block sizes, patched */
	lf_tw_zeros(b, 8);
	lf_tw_zeros(b, 256);       /* ground */
	for (i = 0; i < 256; i++)
		lf_tw_u8(b, 0xff);
	lf_tw_zeros(b, 4096);
	lf_tw_fixed(b, "TEST.RMB", 13);
	for (i = 0; i < 32; i++)
		lf_tw_fixed(b, i < 4 && society_town[column][i].other_name != NULL
		               ? society_town[column][i].other_name : "", 13);

	/* each building: an exterior with model 1000, an empty interior */
	for (i = 0; i < 4; i++) {
		gsize start;

		start = b->len;
		lf_tw_u8(b, 1);
		lf_tw_zeros(b, 4 + 12);
		lf_tw_i16(b, 10);
		lf_tw_u8(b, 0);
		lf_tw_u8(b, 3);
		lf_tw_zeros(b, 12 + 8 + 24 + 4 + 2 + 2 + 10);
		lf_tw_u8(b, 0);
		lf_tw_zeros(b, 4 + 12);
		lf_tw_patch_u32(b, sizes + 4 * i, (guint32)(b->len - start));
	}
	return g_byte_array_free_to_bytes(b);
}

GBytes *
lf_tm6_society_blocks(void)
{
	static const gchar * const names[] = { "GENRAA05.RMB", "TEMPBMD7.RMB", "FILLAM105.RMB" };
	GBytes *records[3];
	GBytes *bsa;
	guint i;

	for (i = 0; i < 3; i++)
		records[i] = society_rmb(i);
	bsa = lf_tw_bsa_names(3, names, records);
	for (i = 0; i < 3; i++)
		g_bytes_unref(records[i]);
	return bsa;
}

/* lf-test-maps.c's location record header (doors, the 112-byte header) */
static void
society_record_element(
	GByteArray  *b,
	const gchar *name
){
	lf_tw_u32(b, 0);                     /* doors */
	lf_tw_u32(b, 1);
	lf_tw_u16(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_i32(b, 1000);
	lf_tw_u32(b, 0);
	lf_tw_i32(b, 2000);
	lf_tw_u16(b, 0x8000);
	lf_tw_u16(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u16(b, 1);
	lf_tw_u16(b, 1234);
	lf_tw_u32(b, 0);
	lf_tw_u16(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_zeros(b, 26);
	lf_tw_fixed(b, name, 32);
	lf_tw_zeros(b, 9);
}

GBytes *
lf_tm6_society_maps(void)
{
	static const guint8 blocks[3][3] = { { 1, 5, 0x80 }, { 13, 7, 0x53 }, { 24, 105, 0xC0 } };
	g_autoptr(GBytes) pitem = NULL;
	g_autoptr(GBytes) ditem = NULL;
	g_autoptr(GBytes) table = NULL;
	g_autoptr(GBytes) names = NULL;
	GByteArray *b;
	guint8 index[64];
	guint8 number[64];
	guint8 character[64];
	guint32 bitfield;
	guint i;

	/* MAPNAMES */
	b = g_byte_array_new();
	lf_tw_u32(b, 1);
	lf_tw_fixed(b, LF_TM6S_TOWN_NAME, 32);
	names = g_byte_array_free_to_bytes(b);

	/* MAPTABLE: one town at map pixel (100, 200) */
	b = g_byte_array_new();
	bitfield = ((guint32)LF_TM_LOC0_LONGITUDE << 8) | 0x80000000u | 0x40000000u;
	lf_tw_i32(b, 200100);
	lf_tw_u32(b, bitfield);
	lf_tw_i32(b, (gint32)((guint32)LF_TM_LOC0_LATITUDE << 8));
	lf_tw_u8(b, 255);
	lf_tw_u32(b, 0);
	table = g_byte_array_free_to_bytes(b);

	/* MAPPITEM: the record, the named buildings, ExteriorData */
	b = g_byte_array_new();
	lf_tw_u32(b, 0);
	society_record_element(b, LF_TM6S_TOWN_NAME);
	lf_tw_u16(b, (guint16)G_N_ELEMENTS(society_named));
	lf_tw_zeros(b, 5);
	for (i = 0; i < G_N_ELEMENTS(society_named); i++) {
		lf_tw_u16(b, society_named[i][0]);
		lf_tw_u32(b, 0);
		lf_tw_u16(b, 0);
		lf_tw_u16(b, 0);
		lf_tw_u32(b, 0);
		lf_tw_u32(b, 0);
		lf_tw_u16(b, society_named[i][1]);
		lf_tw_i16(b, 0);
		lf_tw_u16(b, 0);
		lf_tw_u8(b, (guint8)society_named[i][2]);
		lf_tw_u8(b, (guint8)society_named[i][3]);
	}
	memset(index, 0, sizeof(index));
	memset(number, 0, sizeof(number));
	memset(character, 0, sizeof(character));
	for (i = 0; i < 3; i++) {
		index[i] = blocks[i][0];
		number[i] = blocks[i][1];
		character[i] = blocks[i][2];
	}
	lf_tw_fixed(b, "", 32);
	lf_tw_i32(b, 200100);
	lf_tw_u32(b, 0xABCD);
	lf_tw_u8(b, 3);
	lf_tw_u8(b, 1);
	lf_tw_zeros(b, 4);
	lf_tw_u8(b, 'B');
	lf_tw_u8(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_bytes(b, index, 64);
	lf_tw_bytes(b, number, 64);
	lf_tw_bytes(b, character, 64);
	lf_tw_zeros(b, 34 + 8 + 1 + 22 * 4 + 40 + 4);
	pitem = g_byte_array_free_to_bytes(b);

	/* MAPDITEM: no dungeons */
	b = g_byte_array_new();
	lf_tw_u32(b, 0);
	ditem = g_byte_array_free_to_bytes(b);
	return lf_tm_build_maps_with(pitem, ditem, table, names);
}

/* --- U6.3 (npcs) block --- */

#define PEOPLE_RDB_ROOTS_OFFSET (20 + 750 * 8 + 750 * 4 + 512)

/* RmbBlockFlatObjectRecord / RmbBlockPeopleRecord, 17 bytes */
static void
people_flat(
	GByteArray *b,
	gint32      x,
	gint32      y,
	gint32      z,
	guint16     archive,
	guint16     record,
	gint16      faction,
	guint8      flags
){
	lf_tw_i32(b, x);
	lf_tw_i32(b, y);
	lf_tw_i32(b, z);
	lf_tw_u16(b, (guint16)(archive << 7 | record));
	lf_tw_i16(b, faction);
	lf_tw_u8(b, flags);
}

/* RmbBlock3dObjectRecord, 66 bytes */
static void
people_model(
	GByteArray *b,
	guint32     model_id,
	gint32      x,
	gint32      y,
	gint32      z,
	gint16      y_rotation
){
	lf_tw_i16(b, (gint16)(model_id / 100));
	lf_tw_u8(b, (guint8)(model_id % 100));
	lf_tw_u8(b, 0);
	lf_tw_zeros(b, 12 + 8);
	lf_tw_i32(b, x);
	lf_tw_i32(b, y);
	lf_tw_i32(b, z);
	lf_tw_i32(b, x);
	lf_tw_i32(b, y);
	lf_tw_i32(b, z);
	lf_tw_u32(b, 0);
	lf_tw_i16(b, y_rotation);
	lf_tw_u16(b, 0);
	lf_tw_zeros(b, 4 + 4 + 2);
}

/* RmbBlockHeader with every record count */
static void
people_header(
	GByteArray *b,
	guint8      models,
	guint8      flats,
	guint8      section3,
	guint8      people,
	guint8      doors
){
	lf_tw_u8(b, models);
	lf_tw_u8(b, flats);
	lf_tw_u8(b, section3);
	lf_tw_u8(b, people);
	lf_tw_u8(b, doors);
	lf_tw_zeros(b, 12);
}

/* U13.6: the store building's type and an extra interior model (0: none) */
static guint8  people_store_type = LF_TM6_PEOPLE_STORE_TYPE;
static guint32 people_store_extra;

void
lf_tm6_set_people_store(
	guint8  building_type,
	guint32 extra_model
){
	people_store_type = building_type;
	people_store_extra = extra_model;
}

GBytes *
lf_tm6_people_rmb(void)
{
	GByteArray *b;
	gsize sizes;
	gsize start;
	guint i;

	b = g_byte_array_new();
	lf_tw_u8(b, 2);     /* buildings */
	lf_tw_u8(b, 0);     /* misc models */
	lf_tw_u8(b, 2);     /* misc flats */

	/* building positions */
	for (i = 0; i < 32; i++) {
		lf_tw_u32(b, 0);
		lf_tw_u32(b, 0);
		lf_tw_i32(b, i == 0 ? 1024 : (i == 1 ? 2048 : 0));
		lf_tw_i32(b, i == 0 ? 2048 : (i == 1 ? 1024 : 0));
		lf_tw_i32(b, 0);
	}

	/* building data (26 bytes): name seed, ..., faction at 18, type, quality */
	for (i = 0; i < 32; i++) {
		lf_tw_u16(b, (guint16)(i == LF_TM6_PEOPLE_STORE ? 77 : 0));
		lf_tw_zeros(b, 16);
		lf_tw_u16(b, (guint16)(i == LF_TM6_PEOPLE_STORE ? LF_TM6_FACTION_MERCHANTS : 0));
		lf_tw_i16(b, 0);
		lf_tw_u16(b, 0);
		lf_tw_u8(b, (guint8)(i == LF_TM6_PEOPLE_STORE ? people_store_type : 17));
		lf_tw_u8(b, (guint8)(i == LF_TM6_PEOPLE_STORE ? 12 : 1));
	}
	lf_tw_zeros(b, 32 * 4);    /* section 2 */
	sizes = b->len;
	lf_tw_zeros(b, 32 * 4);

	/* ground: roads, the northern tile row water; no scenery */
	lf_tw_zeros(b, 8);
	for (i = 0; i < 256; i++)
		lf_tw_u8(b, (guint8)(i < 16 ? 0 : 46));
	for (i = 0; i < 256; i++)
		lf_tw_u8(b, 0xff);
	/* automap: a building square */
	for (i = 0; i < 4096; i++) {
		guint x;
		guint y;

		x = i % 64;
		y = i / 64;
		lf_tw_u8(b, (guint8)(x >= LF_TM6_PEOPLE_BLOCKED_MIN && x <= LF_TM6_PEOPLE_BLOCKED_MAX &&
		                     y >= LF_TM6_PEOPLE_BLOCKED_MIN && y <= LF_TM6_PEOPLE_BLOCKED_MAX ? 1 : 0));
	}
	lf_tw_fixed(b, "PEOPLE.RMB", 13);
	lf_tw_zeros(b, 32 * 13);

	/* building 0: a house with a person by its door */
	start = b->len;
	people_header(b, 1, 1, 0, 0, 0);
	people_model(b, 1000, 0, 0, 0, 0);
	people_flat(b, 64, 0, 64, 182, 1, LF_TM6_FACTION_LORD, 0);
	people_header(b, 0, 0, 0, 0, 0);
	lf_tw_patch_u32(b, sizes, (guint32)(b->len - start));

	/* building 1: the store and its people */
	start = b->len;
	people_header(b, 1, 0, 0, 0, 0);
	people_model(b, 1000, 0, 0, 0, 0);
	people_header(b, (guint8)(people_store_extra != 0 ? 3 : 2), 1, 0, 2, 0);
	people_model(b, 1000, 100, -40, 200, 0);
	people_model(b, 2000, 0, 0, 0, 512);
	if (people_store_extra != 0)
		people_model(b, people_store_extra, 800, 0, 500, 0);
	people_flat(b, 64, -32, 128, 199, 8, 0, 0);
	people_flat(b, 400, 0, 300, 182, 2, LF_TM6_FACTION_MERCHANTS, 0);
	people_flat(b, 600, 0, 300, 182, 3, 0, 32);
	lf_tw_patch_u32(b, sizes + 4, (guint32)(b->len - start));

	/* block flats */
	people_flat(b, 100, 0, 200, 210, 1, 0, 0);
	people_flat(b, 2000, 0, -1000, 182, 0, LF_TM6_FACTION_MERCHANTS, 0);
	return g_byte_array_free_to_bytes(b);
}

GBytes *
lf_tm6_people_rdb(void)
{
	static const guint8 types[5] = { 1, 3, 3, 3, 2 };
	static const gint32 pos[5][3] = {
		{ 0, 0, 0 }, { 256, -64, 512 }, { 0, -128, 0 }, { 512, -32, 256 }, { 16, 0, 16 }
	};
	static const gsize res_sizes[5] = { 23, 11, 11, 11, 10 };
	GByteArray *b;
	gsize objects;
	gsize resources;
	gsize unknown_header;
	gsize unknown;
	gsize res;
	guint i;

	b = g_byte_array_new();
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 1);
	lf_tw_u32(b, 1);
	lf_tw_u32(b, PEOPLE_RDB_ROOTS_OFFSET);
	lf_tw_u32(b, 0);
	for (i = 0; i < 750; i++) {
		lf_tw_fixed(b, i == 0 ? "01000" : "", 5);
		lf_tw_fixed(b, "", 3);
	}
	lf_tw_zeros(b, 750 * 4);

	unknown_header = b->len;
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 1);
	lf_tw_u32(b, 2);
	lf_tw_u32(b, 3);
	lf_tw_u32(b, 4);
	lf_tw_zeros(b, 32);
	lf_tw_fixed(b, "DAGR", 4);
	lf_tw_zeros(b, 456);
	g_assert(b->len == PEOPLE_RDB_ROOTS_OFFSET);

	objects = PEOPLE_RDB_ROOTS_OFFSET + 4;
	resources = objects + 5 * 25;
	lf_tw_i32(b, (gint32)objects);

	/* five objects, doubly linked */
	res = resources;
	for (i = 0; i < 5; i++) {
		lf_tw_i32(b, i < 4 ? (gint32)(objects + (i + 1) * 25) : -1);
		lf_tw_i32(b, i > 0 ? (gint32)(objects + (i - 1) * 25) : -1);
		lf_tw_i32(b, pos[i][0]);
		lf_tw_i32(b, pos[i][1]);
		lf_tw_i32(b, pos[i][2]);
		lf_tw_u8(b, types[i]);
		lf_tw_u32(b, (guint32)res);
		res += res_sizes[i];
	}

	/* model resource (23 bytes) */
	lf_tw_i32(b, 0);
	lf_tw_i32(b, 0);
	lf_tw_i32(b, 0);
	lf_tw_u16(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_i32(b, 0);

	/* flat resources (11 bytes): texture, flags, magnitude, sound, next, action */
	lf_tw_u16(b, (guint16)(199 << 7 | 10));
	lf_tw_zeros(b, 4);
	lf_tw_i32(b, -1);
	lf_tw_u8(b, 0);
	lf_tw_u16(b, (guint16)(210 << 7 | 1));
	lf_tw_zeros(b, 4);
	lf_tw_i32(b, -1);
	lf_tw_u8(b, 0);
	lf_tw_u16(b, (guint16)(182 << 7 | 1));
	lf_tw_u16(b, 32);
	lf_tw_u8(b, (guint8)(LF_TM6_FACTION_LORD & 0xff));
	lf_tw_u8(b, (guint8)(LF_TM6_FACTION_LORD >> 8));
	lf_tw_i32(b, -1);
	lf_tw_u8(b, 0);

	/* light resource (10 bytes) */
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u16(b, 512);

	/* unknown list: one stored entry and a terminator */
	unknown = b->len;
	lf_tw_patch_u32(b, unknown_header, (guint32)unknown);
	lf_tw_i32(b, (gint32)(unknown + 10));
	lf_tw_i16(b, 1);
	lf_tw_i32(b, 0);
	lf_tw_i32(b, -1);
	lf_tw_i16(b, 0);
	lf_tw_i32(b, 0);
	return g_byte_array_free_to_bytes(b);
}

static const gchar flats_cfg_text[] =
	"182 1\r\n"
	"an invented lord\r\n"
	"2\r\n"
	"0\r\n"
	"0\r\n"
	"7\r\n"
	"\r\n"
	"182 2\r\n"
	"an invented trader\r\n"
	"1\r\n"
	"0\r\n"
	"0\r\n"
	"9\r\n";

GBytes *
lf_tm6_flats_cfg(void)
{
	return g_bytes_new_static(flats_cfg_text, strlen(flats_cfg_text));
}

/* writes @bytes as ARENA2/@name */
static void
people_write(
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

/* adds @name once, with the record @make() returns */
static void
people_add_block(
	GPtrArray   *names,
	GPtrArray   *records,
	const gchar *name,
	gboolean     dungeon
){
	guint i;

	for (i = 0; i < names->len; i++) {
		if (g_ascii_strcasecmp((const gchar *)g_ptr_array_index(names, i), name) == 0)
			return;
	}
	g_ptr_array_add(names, g_strdup(name));
	g_ptr_array_add(records, dungeon ? lf_tm6_people_rdb() : lf_tm6_people_rmb());
}

void
lf_tm6_add_people_data(const gchar *arena2)
{
	g_autoptr(GBytes) namegen = NULL;
	g_autoptr(GBytes) flats = NULL;
	g_autoptr(GBytes) maps_bytes = NULL;
	g_autoptr(GBytes) blocks = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(GPtrArray) names = NULL;
	g_autoptr(GPtrArray) records = NULL;
	g_autoptr(GError) error = NULL;
	guint r;

	lf_tm6_add_m6_data(arena2);
	lf_td_add_interior_data(arena2);
	namegen = lf_tm4_namegen();
	people_write(arena2, "NAMEGEN.DAT", namegen);
	flats = lf_tm6_flats_cfg();
	people_write(arena2, "FLATS.CFG", flats);

	/* every block the fixture's locations name */
	maps_bytes = lf_tm_build_maps(LF_TM_CORRUPT_NONE);
	maps = lf_maps_file_new_from_bytes(maps_bytes, &error);
	g_assert_no_error(error);
	names = g_ptr_array_new_with_free_func(g_free);
	records = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
	for (r = 0; r < lf_maps_file_get_region_count(maps); r++) {
		g_autoptr(LfRegion) region = NULL;
		guint l;

		region = lf_maps_file_get_region(maps, r, &error);
		g_assert_no_error(error);
		for (l = 0; l < lf_region_get_location_count(region); l++) {
			g_autoptr(LfLocation) location = NULL;
			const gchar * const *exterior;
			const LfDungeonBlock *dungeon;
			guint n;
			guint i;

			location = lf_maps_file_get_location(maps, r, l, &error);
			g_assert_no_error(error);
			exterior = lf_location_get_block_names(location, &n);
			for (i = 0; i < n; i++)
				people_add_block(names, records, exterior[i], FALSE);
			dungeon = lf_location_get_dungeon_blocks(location, &n);
			for (i = 0; i < n; i++)
				people_add_block(names, records, dungeon[i].block_name, TRUE);
		}
	}
	blocks = lf_tw_bsa_names(names->len, (const gchar * const *)names->pdata,
	                         (GBytes * const *)records->pdata);
	people_write(arena2, "BLOCKS.BSA", blocks);
}

/* --- U6.4 (talk) block --- */

typedef struct {
	guint16  id;
	GString *text;
} Tm6Record;

static gint
tm6_compare_records(
	gconstpointer a,
	gconstpointer b
){
	return (gint)((const Tm6Record *)a)->id - (gint)((const Tm6Record *)b)->id;
}

/* a record; "|" in @text separates variants (0xff), "\n" lines (0xfc) */
static void
tm6_add_record(
	GArray      *records,
	guint        id,
	const gchar *text
){
	Tm6Record record;
	const gchar *p;

	record.id = (guint16)id;
	record.text = g_string_new(NULL);
	for (p = text; *p != '\0'; p++) {
		if (*p == '|')
			g_string_append_c(record.text, (gchar)0xff);
		else if (*p == '\n')
			g_string_append_c(record.text, (gchar)0xfc);
		else
			g_string_append_c(record.text, *p);
	}
	g_array_append_val(records, record);
}

/* whether answer record @id is one of the "knows" ones (DFU tables) */
static gboolean
tm6_knows_record(guint id)
{
	return (id >= 7255 && id <= 7264) || (id >= 7270 && id <= 7279) || (id >= 7285 && id <= 7294);
}

GBytes *
lf_tm6_talk_text_rsc(void)
{
	g_autoptr(GArray) records = NULL;
	GByteArray *b;
	guint32 offset;
	guint i;

	records = g_array_new(FALSE, FALSE, sizeof(Tm6Record));
	tm6_add_record(records, 10, "Try %fcn for %key.");
	tm6_add_record(records, 11, "No %key in this region.");
	tm6_add_record(records, LF_TM6_TEXT_JOKE, "Joke one.|Joke two.");
	for (i = 201; i <= 208; i++) {
		g_autofree gchar *oath = g_strdup_printf("By oath %u!", i);

		tm6_add_record(records, i, oath);
	}
	for (i = 860; i <= 895; i++) {
		g_autofree gchar *fact = g_strdup_printf("Organization fact %u about %%key.", i);

		tm6_add_record(records, i, fact);
	}
	tm6_add_record(records, 1400, "%fx1 and %fx2 are allies now.");
	tm6_add_record(records, 1401, "%fx1 quarrels with %fx2 in %reg.");
	tm6_add_record(records, 1457, "No news today.");
	tm6_add_record(records, 7205, "Nobody answers you.");
	tm6_add_record(records, 7206, "Greet dislike %pcf.");
	tm6_add_record(records, 7207, "Greet neutral %pcf.");
	tm6_add_record(records, 7208, "Greet like %pcf.");
	tm6_add_record(records, 7209, "Greet very like %pcf.");
	tm6_add_record(records, 7211, "Any work?");
	tm6_add_record(records, 7212, "%1com Pray tell me about %key.");
	tm6_add_record(records, 7213, "%1com Tell me about %key.");
	tm6_add_record(records, 7214, "%1com Talk about %key.");
	tm6_add_record(records, 7215, "Greetings, %n.");
	tm6_add_record(records, 7216, "Hello, %n.");
	tm6_add_record(records, 7217, "Hey, %n.");
	tm6_add_record(records, 7218, "Pardon me.");
	tm6_add_record(records, 7219, "Also,");
	tm6_add_record(records, 7220, "And,");
	tm6_add_record(records, 7221, "good sir");
	tm6_add_record(records, 7222, "stranger");
	tm6_add_record(records, 7223, "you");
	tm6_add_record(records, 7225, "%1com Pray where is %key?");
	tm6_add_record(records, 7226, "%1com Where is %key?");
	tm6_add_record(records, 7227, "%1com Where's %key?");
	tm6_add_record(records, 7231, "%1com Pray, any news?");
	tm6_add_record(records, 7232, "%1com Any news?");
	tm6_add_record(records, 7233, "%1com News?");
	for (i = 7250; i <= 7294; i++) {
		g_autofree gchar *answer = NULL;

		answer = tm6_knows_record(i) ? g_strdup_printf("Answer %u: %%hnt", i)
		                             : g_strdup_printf("Answer %u: I know nothing of %%key.", i);
		tm6_add_record(records, i, answer);
	}
	tm6_add_record(records, 7304, "Answer 7304: Get lost.");
	tm6_add_record(records, 7332, "I will mark %loc on your map.");
	tm6_add_record(records, 7333, "%key is in the %di|ern part of town.");
	tm6_add_record(records, 8075, "No work for you, %pcf.");
	tm6_add_record(records, 8076, "See %pqn at %pqp.");
	tm6_add_record(records, 8077, "Go see %pqn at %pqp, %g pays well.");
	tm6_add_record(records, 8078, "There is no work here.");
	for (i = 8550; i <= 8571; i++) {
		g_autofree gchar *greeting = g_strdup_printf("Faction greeting %u from %%fnpc to %%fpc.", i);

		tm6_add_record(records, i, greeting);
	}
	tm6_add_record(records, LF_TM6_TEXT_MACROS, "Hi %pcn of %cn, %tim on %dat. %zzz 50%");
	tm6_add_record(records, LF_TM6_TEXT_VARIANTS, "First %pcf|Second %pcf|Third");
	tm6_add_record(records, LF_TM6_TEXT_LINES, "Line one %pcn\nLine two");
	g_array_sort(records, tm6_compare_records);

	/* header: (id, offset) per record and the 0xffff end */
	b = g_byte_array_new();
	lf_tw_u16(b, (guint16)((records->len + 1) * 6));
	offset = 2 + (records->len + 1) * 6;
	for (i = 0; i < records->len; i++) {
		Tm6Record *record;

		record = &g_array_index(records, Tm6Record, i);
		lf_tw_u16(b, record->id);
		lf_tw_u32(b, offset);
		offset += (guint32)record->text->len + 1;
	}
	lf_tw_u16(b, 0xffff);
	lf_tw_u32(b, 0);
	for (i = 0; i < records->len; i++) {
		Tm6Record *record;

		record = &g_array_index(records, Tm6Record, i);
		lf_tw_bytes(b, record->text->str, record->text->len);
		lf_tw_u8(b, 0xfe);
		g_string_free(record->text, TRUE);
	}
	return g_byte_array_free_to_bytes(b);
}

void
lf_tm6_add_talk_data(const gchar *arena2)
{
	g_autoptr(GBytes) text = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	lf_tm6_add_m6_data(arena2);
	text = lf_tm6_talk_text_rsc();
	path = g_build_filename(arena2, "TEXT.RSC", NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)g_bytes_get_data(text, NULL),
	                                  (gssize)g_bytes_get_size(text), &error));
	g_assert_no_error(error);
}

/* --- U6.5 (economy) block --- */

gint
lf_tm6_add_building(
	LfSession      *session,
	LfBuildingType  type,
	guint           block_x,
	guint           block_y,
	guint           record,
	gint            quality,
	gint            faction,
	const gchar    *name
){
	LfBuildingInfo info;

	memset(&info, 0, sizeof(info));
	info.key = lf_building_directory_make_key(block_x, block_y, record);
	info.block_x = block_x;
	info.block_y = block_y;
	info.record = record;
	info.building_type = type;
	info.faction_id = faction;
	info.quality = quality;
	info.name = (gchar *)name;
	g_assert_nonnull(lf_economy_add_building(lf_session_get_economy(session), &info));
	return info.key;
}

/* --- U6.6 (crime) block --- */

/* --- U6.7 (quests) block --- */

/* the building records of lf_tm6_quest_rmb(): type, faction, quality, seed */
typedef struct {
	guint8   type;
	guint16  faction;
	guint8   quality;
	guint16  seed;
	gint32   spawn[3];     /* x, y, z, or x = -1: none */
	gint32   item[3];
} TqBuilding;

static const TqBuilding tq_buildings[4] = {
	{ 15, 0, 5, 11, { 100, 0, 200 }, { 300, 0, 400 } },
	{ 11, 202, 9, 12, { 64, 0, 64 }, { -1, 0, 0 } },
	{ 17, 0, 3, 13, { -1, 0, 0 }, { 32, 0, 32 } },
	{ 0, 0, 1, 14, { -1, 0, 0 }, { -1, 0, 0 } }
};

/* one RMB flat record */
static void
tq_flat(
	GByteArray *b,
	gint32      x,
	gint32      y,
	gint32      z,
	guint16     archive,
	guint16     record
){
	lf_tw_i32(b, x);
	lf_tw_i32(b, y);
	lf_tw_i32(b, z);
	lf_tw_u16(b, (guint16)(archive << 7 | record));
	lf_tw_i16(b, 0);
	lf_tw_u8(b, 0);
}

/* one RMB 3D object record of model @model_id at the origin */
static void
tq_model(
	GByteArray *b,
	guint32     model_id
){
	lf_tw_i16(b, (gint16)(model_id / 100));
	lf_tw_u8(b, (guint8)(model_id % 100));
	lf_tw_u8(b, 0);
	lf_tw_zeros(b, 12 + 8);
	lf_tw_zeros(b, 6 * 4);
	lf_tw_u32(b, 0);
	lf_tw_i16(b, 0);
	lf_tw_u16(b, 0);
	lf_tw_zeros(b, 4 + 4 + 2);
}

/* an RMB record set header: models, flats, section 3, people, doors */
static void
tq_header(
	GByteArray *b,
	guint8      models,
	guint8      flats
){
	lf_tw_u8(b, models);
	lf_tw_u8(b, flats);
	lf_tw_u8(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_zeros(b, 12);
}

GBytes *
lf_tm6_quest_rmb(void)
{
	GByteArray *b;
	gsize sizes;
	gsize start;
	guint i;

	b = g_byte_array_new();
	lf_tw_u8(b, 4);     /* buildings */
	lf_tw_u8(b, 0);     /* misc models */
	lf_tw_u8(b, 0);     /* misc flats */

	/* block positions */
	for (i = 0; i < 32; i++) {
		lf_tw_u32(b, 0);
		lf_tw_u32(b, 0);
		lf_tw_i32(b, i < 4 ? (gint32)(i * 1024) : 0);
		lf_tw_i32(b, i < 4 ? 512 : 0);
		lf_tw_i32(b, 0);
	}
	/* building data: seed, 16 unknown bytes, faction, sector, location id, type, quality */
	for (i = 0; i < 32; i++) {
		if (i < 4) {
			lf_tw_u16(b, tq_buildings[i].seed);
			lf_tw_zeros(b, 16);
			lf_tw_u16(b, tq_buildings[i].faction);
			lf_tw_i16(b, 0);
			lf_tw_u16(b, 0);
			lf_tw_u8(b, tq_buildings[i].type);
			lf_tw_u8(b, tq_buildings[i].quality);
		} else {
			lf_tw_zeros(b, 26);
		}
	}
	lf_tw_zeros(b, 32 * 4);    /* section 2 */
	sizes = b->len;
	lf_tw_zeros(b, 32 * 4);

	lf_tw_zeros(b, 8);
	lf_tw_zeros(b, 256);       /* ground tiles */
	for (i = 0; i < 256; i++)
		lf_tw_u8(b, 0xff);
	lf_tw_zeros(b, 4096);
	lf_tw_fixed(b, "TQ.RMB", 13);
	lf_tw_zeros(b, 32 * 13);

	for (i = 0; i < 4; i++) {
		guint8 flats;

		start = b->len;
		tq_header(b, 1, 0);
		tq_model(b, 1000);
		flats = (guint8)((tq_buildings[i].spawn[0] >= 0 ? 1 : 0) +
		                 (tq_buildings[i].item[0] >= 0 ? 1 : 0) + 1);
		tq_header(b, 0, flats);
		if (tq_buildings[i].spawn[0] >= 0)
			tq_flat(b, tq_buildings[i].spawn[0], tq_buildings[i].spawn[1],
			        tq_buildings[i].spawn[2], 199, 11);
		if (tq_buildings[i].item[0] >= 0)
			tq_flat(b, tq_buildings[i].item[0], tq_buildings[i].item[1],
			        tq_buildings[i].item[2], 199, 18);
		/* an editor flat that is no quest marker */
		tq_flat(b, 10, 0, 10, 199, 19);
		lf_tw_patch_u32(b, sizes + 4 * i, (guint32)(b->len - start));
	}
	return g_byte_array_free_to_bytes(b);
}

GBytes *
lf_tm6_quest_blocks(const gchar * const *names)
{
	g_autoptr(GPtrArray) records = NULL;
	guint n;
	guint i;

	n = g_strv_length((gchar **)names);
	records = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
	for (i = 0; i < n; i++)
		g_ptr_array_add(records, lf_tm6_quest_rmb());
	return lf_tw_bsa_names(n, names, (GBytes * const *)records->pdata);
}

/* invented Quests-*.txt tables (made-up names and numbers) */
static const struct {
	const gchar *file;
	const gchar *text;
} tq_tables[] = {
	{ "Quests-Places.txt",
	  "-- invented test places\n"
	  "schema: *name,p1,p2,p3\n"
	  "tavern,       0, 15, 0\n"
	  "house,        0, -1, 1\n"
	  "guildhall,    0, 11, 0\n"
	  "dungeon,      1, -1, 0\n"
	  "ruinedcastle, 1, 11, 0\n"
	  "keepland,     2, 7, 0\n"
	  "docks,        1234, 0, -1\n"
	  "oldkeep,      4322, 0, -1\n" },
	{ "Quests-Foes.txt",
	  "schema: id,*name\n"
	  "0,   Rat\n" },
	{ "Quests-Items.txt",
	  "schema: *name,p1,p2\n"
	  "letter,  9, 5\n" },
	{ "Quests-Factions.txt",
	  "schema: *name,p1,p2,p3\n"
	  "Innkeeper,     0, 15, 0\n"
	  "Questor,       0, 21, 0\n"
	  "Lord_Fixture,  0, -1, 206\n" },
	{ "Quests-GlobalVars.txt",
	  "schema: id,*name\n"
	  "0, TestFlagA\n" },
	{ "Quests-StaticMessages.txt",
	  "schema: id,*name\n"
	  "0,    Message\n"
	  "1000, QuestorOffer\n"
	  "1001, RefuseQuest\n"
	  "1002, AcceptQuest\n"
	  "1003, QuestFail\n"
	  "1004, QuestComplete\n"
	  "1010, QuestLogEntry\n" }
};

/* invented quests: name, text */
static const struct {
	const gchar *name;
	const gchar *text;
} tq_quests[] = {
	{ "TQTOWN",
	  "Quest: TQTOWN\n"
	  "DisplayName: The Tavern Test\n"
	  "-- An invented quest for the hermetic tests.\n"
	  "\n"
	  "QRC:\n"
	  "\n"
	  "QuestorOffer:  [1000]\n"
	  "<ce>Take this note to _keeper_ at _inn_, %pcn.\n"
	  "\n"
	  "RefuseQuest:  [1001]\n"
	  "<ce>Pity.\n"
	  "\n"
	  "AcceptQuest:  [1002]\n"
	  "<ce>Hurry to ___inn_.\n"
	  "\n"
	  "QuestLogEntry:  [1010]\n"
	  "%qdt: I must find _keeper_ at _inn_ in __inn_.\n"
	  "\n"
	  "Message:  1011\n"
	  "_keeper_ reads the note and %g1 nods.\n"
	  "\n"
	  "Message:  1012\n"
	  "The note says hello.\n"
	  "\n"
	  "Message:  1013\n"
	  "Ask _keeper_ about the note.\n"
	  "\n"
	  "QBN:\n"
	  "Item _note_ letter used 1012\n"
	  "Item _reward_ gold range 10 to 10\n"
	  "\n"
	  "Person _keeper_ group Innkeeper male local anyInfo 1013\n"
	  "\n"
	  "Place _inn_ local tavern\n"
	  "Place _home_ local house\n"
	  "\n"
	  "Foe _rats_ is 2 Rat\n"
	  "\n"
	  "--\tQuest start-up:\n"
	  "\tlog 1010 step 0\n"
	  "\tplace npc _keeper_ at _inn_\n"
	  "\tplace item _note_ at _home_\n"
	  "\tplace foe _rats_ at _home_\n"
	  "\tadd dialog for person _keeper_\n"
	  "\trumor mill 1013\n"
	  "\n"
	  "_delivered_ task:\n"
	  "\ttoting _note_ and _keeper_ clicked saying 1011\n"
	  "\tgive pc _reward_\n"
	  "\tchange repute with _keeper_ by +7\n"
	  "\tend quest\n" },
	{ "TQFAR",
	  "Quest: TQFAR\n"
	  "QRC:\n"
	  "\n"
	  "Message:  1011\n"
	  "Off to ___ruin_.\n"
	  "\n"
	  "QBN:\n"
	  "Person _lord_ named Lord_Fixture\n"
	  "\n"
	  "Place _docks_ permanent docks\n"
	  "Place _ruin_ remote ruinedcastle\n"
	  "Place _area_ remote keepland\n"
	  "\n"
	  "--\tQuest start-up:\n"
	  "\tplace npc _lord_ at _ruin_\n"
	  "\treveal _area_\n"
	  "\n"
	  "variable _go_\n"
	  "\n"
	  "_travel_ task:\n"
	  "\twhen _go_\n"
	  "\tsay 1011\n"
	  "\tteleport pc to _ruin_\n" },
	{ "TQKEEP",
	  "Quest: TQKEEP\n"
	  "QRC:\n"
	  "Message:  1011\n"
	  "The keep.\n"
	  "\n"
	  "QBN:\n"
	  "Place _keep_ permanent oldkeep\n"
	  "\n"
	  "\tpc at _keep_ set _there_\n"
	  "\n"
	  "variable _there_\n" },
	{ "M0C00Y90",
	  "Quest: M0C00Y90\n"
	  "DisplayName: Swords Wanted\n"
	  "QRC:\n"
	  "\n"
	  "QuestorOffer:  [1000]\n"
	  "<ce>_giver_ needs rats culled at _den_.\n"
	  "\n"
	  "RefuseQuest:  [1001]\n"
	  "<ce>Another time, then.\n"
	  "\n"
	  "AcceptQuest:  [1002]\n"
	  "<ce>Go to _den_.\n"
	  "\n"
	  "QuestLogEntry:  [1010]\n"
	  "_giver_ wants _den_ cleared.\n"
	  "\n"
	  "QBN:\n"
	  "Person _giver_ group Questor\n"
	  "\n"
	  "Place _den_ remote dungeon\n"
	  "\n"
	  "Foe _rats_ is 2 Rat\n"
	  "\n"
	  "--\tQuest start-up:\n"
	  "\tlog 1010 step 0\n"
	  "\tplace foe _rats_ at _den_\n"
	  "\n"
	  "_cleared_ task:\n"
	  "\tkilled 2 _rats_\n"
	  "\tend quest\n" },
	{ "M0B00Y91", "Quest: M0B00Y91\nQRC:\nQuestorOffer:  [1000]\nWork for members.\n\nQBN:\n\tlog 1000 step 0\n" },
	{ "M0B20Y92", "Quest: M0B20Y92\nQRC:\nQuestorOffer:  [1000]\nWork for veterans.\n\nQBN:\n\tlog 1000 step 0\n" },
	{ "E0B00Y93", "Quest: E0B00Y93\nQRC:\nQuestorOffer:  [1000]\nWork for one divine.\n\nQBN:\n\tlog 1000 step 0\n" },
	{ "C0B00Y94", "Quest: C0B00Y94\nQRC:\nQuestorOffer:  [1000]\nWork for any temple.\n\nQBN:\n\tlog 1000 step 0\n" },
	{ "K0C01Y95", "Quest: K0C01Y95\nQRC:\nQuestorOffer:  [1000]\nTrade once.\n\nQBN:\n\tlog 1000 step 0\n" },
	{ "K0C30Y96", "Quest: K0C30Y96\nQRC:\nQuestorOffer:  [1000]\nTrade later.\n\nQBN:\n\tlog 1000 step 0\n" },
	{ "R0C00Y97", "Quest: R0C00Y97\nQRC:\nQuestorOffer:  [1000]\nCourtly work.\n\nQBN:\n\tlog 1000 step 0\n" },
	{ "Z0C00Y98", "Quest: Z0C00Y98\nQRC:\nQuestorOffer:  [1000]\nA summoning.\n\nQBN:\n\tlog 1000 step 0\n" },
	{ "M0A00Y99", "Quest: M0A00Y99\nQRC:\nQuestorOffer:  [1000]\nAn invitation.\n\nQBN:\n\tlog 1000 step 0\n" }
};

void
lf_tm6_write_quest_pack(const gchar *dir)
{
	g_autofree gchar *tables = NULL;
	g_autofree gchar *quests = NULL;
	guint i;

	tables = g_build_filename(dir, "Tables", NULL);
	quests = g_build_filename(dir, "Quests", NULL);
	g_assert_cmpint(g_mkdir_with_parents(tables, 0700), ==, 0);
	g_assert_cmpint(g_mkdir_with_parents(quests, 0700), ==, 0);
	for (i = 0; i < G_N_ELEMENTS(tq_tables); i++) {
		g_autofree gchar *path = NULL;
		g_autoptr(GError) error = NULL;

		path = g_build_filename(tables, tq_tables[i].file, NULL);
		g_assert_true(g_file_set_contents(path, tq_tables[i].text, -1, &error));
		g_assert_no_error(error);
	}
	for (i = 0; i < G_N_ELEMENTS(tq_quests); i++) {
		g_autofree gchar *file = NULL;
		g_autofree gchar *path = NULL;
		g_autoptr(GError) error = NULL;

		file = g_strdup_printf("%s.txt", tq_quests[i].name);
		path = g_build_filename(quests, file, NULL);
		g_assert_true(g_file_set_contents(path, tq_quests[i].text, -1, &error));
		g_assert_no_error(error);
	}
}
