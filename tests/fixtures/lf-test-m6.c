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
	"\tggroup: 11\r\n";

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

/* --- U6.4 (talk) block --- */

/* --- U6.5 (economy) block --- */

/* --- U6.6 (crime) block --- */

/* --- U6.7 (quests) block --- */
