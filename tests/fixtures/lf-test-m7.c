/*
 * lf-test-m7.c - shared fixtures of the M7 contract and units
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-test-m7.h.  Invented text only.
 */

#include "fixtures/lf-test-m7.h"
#include "fixtures/lf-test-m5.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-writer.h"

#include <string.h>

/* the global variables: 0 as the M6 pack, the endings' numbers, one more */
static const gchar global_vars[] =
	"schema: id,*name\n"
	"0,  TestFlagA\n"
	"11, TestEndingA\n"
	"12, TestEndingB\n"
	"13, TestEndingC\n"
	"14, TestEndingD\n"
	"16, TestEndingE\n"
	"17, TestEndingF\n"
	"18, TestEndingG\n"
	"31, TestMetSomeone\n";

static const struct {
	const gchar *name;
	const gchar *text;
} story_quests[] = {
	{ LF_TM7_STORY_QUEST,
	  "Quest: S0000990\n"
	  "QRC:\n"
	  "Message:  1011\n"
	  "A story begins.\n"
	  "\n"
	  "QBN:\n"
	  "--\tQuest start-up:\n"
	  "\tplay video 5\n"
	  "\tsay 1011\n"
	  "\tsetvar TestMetSomeone\n" },
	{ LF_TM7_ENDING_QUEST,
	  "Quest: S0000991\n"
	  "QRC:\n"
	  "Message:  1011\n"
	  "The story ends.\n"
	  "\n"
	  "QBN:\n"
	  /* "GlobalName _symbol_" links a task to the global (Parser.cs);
	   * U7.1: "TestEndingG task:" declared an unlinked task */
	  "TestEndingG _ending_\n"
	  "\tplay video 10\n"
	  "\tsay 1011\n"
	  "\tend quest\n" }
};

void
lf_tm7_write_story_pack(const gchar *dir)
{
	g_autofree gchar *tables = NULL;
	g_autofree gchar *quests = NULL;
	g_autofree gchar *vars = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	lf_tm6_write_quest_pack(dir);
	tables = g_build_filename(dir, "Tables", NULL);
	quests = g_build_filename(dir, "Quests", NULL);
	vars = g_build_filename(tables, "Quests-GlobalVars.txt", NULL);
	g_assert_true(g_file_set_contents(vars, global_vars, -1, &error));
	g_assert_no_error(error);
	for (i = 0; i < G_N_ELEMENTS(story_quests); i++) {
		g_autofree gchar *file = NULL;
		g_autofree gchar *path = NULL;

		file = g_strdup_printf("%s.txt", story_quests[i].name);
		path = g_build_filename(quests, file, NULL);
		g_assert_true(g_file_set_contents(path, story_quests[i].text, -1, &error));
		g_assert_no_error(error);
	}
}

/* ------------------------------------------------------------------ */
/* U7.1 (m7-mainquest)                                                 */
/* ------------------------------------------------------------------ */

/* the item and foe names the U7.1 quests use (invented) */
static const gchar mainquest_items[] =
	"schema: *name,p1,p2\n"
	"letter,        9, 5\n"
	"test_relic,    5, 6\n"
	"test_trinket,  4, -1\n";

static const gchar mainquest_foes[] =
	"schema: id,*name\n"
	"0,   Rat\n";

/* LF_TM5_SPELL_BALM (97) under an invented name */
static const gchar mainquest_spells[] =
	"schema: id,*name\n"
	"97,  Test_Balm\n";

static const struct {
	const gchar *name;
	const gchar *text;
} mainquest_quests[] = {
	{ LF_TM7_SONG_QUEST,
	  "Quest: S0000992\n"
	  "QRC:\n"
	  "Message:  1011\n"
	  "A tune plays.\n"
	  "\n"
	  "QBN:\n"
	  "--\tQuest start-up:\n"
	  "\tplay song song_d1\n"
	  "\tsay 1011\n" },
	{ LF_TM7_RELIC_QUEST,
	  "Quest: S0000993\n"
	  "QRC:\n"
	  "Message:  1011\n"
	  "Relics for you.\n"
	  "\n"
	  "QBN:\n"
	  "Item _relic_ test_relic\n"
	  "Item _trinket_ test_trinket\n"
	  "Item _note_ letter\n"
	  "\n"
	  "Foe _rats_ is 2 Rat\n"
	  "\n"
	  "--\tQuest start-up:\n"
	  "\tgive pc _relic_\n"
	  "\tgive pc _trinket_\n"
	  "\tsay 1011\n"
	  "\thave _note_ set _carried_\n"
	  "\n"
	  "variable _arm_\n"
	  "\n"
	  "_armed_ task:\n"
	  "\twhen _arm_\n"
	  "\trestrain foe _rats_\n"
	  "\tgive item _note_ to _rats_\n"
	  "\tcast Test_Balm spell on _rats_\n"
	  "\tcreate foe _rats_ every 1 minutes 1 times with 100% success\n"
	  "\n"
	  "variable _carried_\n" }
};

void
lf_tm7_write_mainquest_pack(const gchar *dir)
{
	g_autofree gchar *tables = NULL;
	g_autofree gchar *quests = NULL;
	g_autofree gchar *items = NULL;
	g_autofree gchar *foes = NULL;
	g_autofree gchar *spells = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	lf_tm7_write_story_pack(dir);
	tables = g_build_filename(dir, "Tables", NULL);
	quests = g_build_filename(dir, "Quests", NULL);
	items = g_build_filename(tables, "Quests-Items.txt", NULL);
	g_assert_true(g_file_set_contents(items, mainquest_items, -1, &error));
	g_assert_no_error(error);
	foes = g_build_filename(tables, "Quests-Foes.txt", NULL);
	g_assert_true(g_file_set_contents(foes, mainquest_foes, -1, &error));
	g_assert_no_error(error);
	spells = g_build_filename(tables, "Quests-Spells.txt", NULL);
	g_assert_true(g_file_set_contents(spells, mainquest_spells, -1, &error));
	g_assert_no_error(error);
	for (i = 0; i < G_N_ELEMENTS(mainquest_quests); i++) {
		g_autofree gchar *file = NULL;
		g_autofree gchar *path = NULL;

		file = g_strdup_printf("%s.txt", mainquest_quests[i].name);
		path = g_build_filename(quests, file, NULL);
		g_assert_true(g_file_set_contents(path, mainquest_quests[i].text, -1, &error));
		g_assert_no_error(error);
	}
}

GBytes *
lf_tm7_mainquest_text_rsc(void)
{
	/* sorted by id; invented text */
	static const struct {
		guint16      id;
		const gchar *text;
	} records[] = {
		{ 5400 + LF_TM7_TEXT_QUESTION, "Invented: who guards %pcn?\xfd" "Say it.\xfd" },
		{ 5400 + LF_TM7_TEXT_QUESTION + 256, "\"Warden,the Warden\"" },
		{ 8600 + LF_TM7_TEXT_SHOW, "Invented: the gate is shut.\xfd" }
	};
	GByteArray *b;
	guint32 offset;
	guint i;

	b = g_byte_array_new();
	lf_tw_u16(b, (guint16)((G_N_ELEMENTS(records) + 1) * 6));
	offset = 2 + (guint32)(G_N_ELEMENTS(records) + 1) * 6;
	for (i = 0; i < G_N_ELEMENTS(records); i++) {
		lf_tw_u16(b, records[i].id);
		lf_tw_u32(b, offset);
		offset += (guint32)strlen(records[i].text) + 1;
	}
	lf_tw_u16(b, 0xffff);
	lf_tw_u32(b, 0);
	for (i = 0; i < G_N_ELEMENTS(records); i++) {
		lf_tw_bytes(b, records[i].text, strlen(records[i].text));
		lf_tw_u8(b, 0xfe);
	}
	return g_byte_array_free_to_bytes(b);
}

GBytes *
lf_tm7_midi_bsa(void)
{
	static const gchar song[] = "HMI-INVENTED-SONG";
	const gchar *names[1];
	g_autoptr(GBytes) record = NULL;
	GBytes *records[1];

	names[0] = LF_TM7_SONG_FILE;
	record = g_bytes_new_static(song, sizeof(song));
	records[0] = record;
	return lf_tw_bsa_names(1, names, (GBytes * const *)records);
}

/* one 62-byte MAGIC.DEF template with one enchantment */
static void
magic_template(
	GByteArray  *b,
	const gchar *name,
	guint8       type,
	gint8        enchantment,
	gint8        param
){
	guint i;

	lf_tw_fixed(b, name, 32);
	lf_tw_u8(b, type);
	lf_tw_u8(b, 3);           /* group and index of a base item */
	lf_tw_u8(b, 1);
	for (i = 0; i < LF_MAGIC_ITEM_ENCHANTMENT_COUNT; i++) {
		lf_tw_u8(b, i == 0 ? (guint8)enchantment : 0xff);
		lf_tw_u8(b, i == 0 ? (guint8)param : 0xff);
	}
	lf_tw_i16(b, 30);         /* uses */
	lf_tw_i32(b, 9000);       /* value */
	lf_tw_u8(b, 2);           /* material */
}

GBytes *
lf_tm7_magic_def(void)
{
	GByteArray *b;
	guint i;

	b = g_byte_array_new();
	lf_tw_i32(b, 1 + LF_ARTIFACT_COUNT);
	magic_template(b, "Invented Charm", LF_MAGIC_ITEM_TYPE_REGULAR,
	               LF_ENCHANTMENT_TYPE_CAST_WHEN_USED, LF_TM5_SPELL_BALM);
	for (i = 0; i < LF_ARTIFACT_COUNT; i++) {
		g_autofree gchar *name = g_strdup_printf("Invented Relic %u", i);

		magic_template(b, name, LF_MAGIC_ITEM_TYPE_ARTIFACT_CLASS2,
		               LF_ENCHANTMENT_TYPE_CAST_WHEN_USED, LF_TM5_SPELL_BALM);
	}
	return g_byte_array_free_to_bytes(b);
}

/* --- U7.2 (m7-certify) --- */

static const gchar certify_quest[] =
	"Quest: TQCERT\n"
	"DisplayName: The Certified Errand\n"
	"-- An invented quest for the certification harness tests.\n"
	"QRC:\n"
	"\n"
	"QuestLogEntry:  [1010]\n"
	"Bring the gem from _ruin_ to _gate_.\n"
	"\n"
	"Message:  1011\n"
	"_gate_ takes the gem.\n"
	"\n"
	"QBN:\n"
	"Item _gem_ letter\n"
	"\n"
	"Person _gate_ group Innkeeper male local\n"
	"\n"
	"Place _inn_ local tavern\n"
	"Place _ruin_ remote ruinedcastle\n"
	"\n"
	"Foe _ghoul_ is 1 Rat\n"
	"\n"
	"--\tQuest start-up:\n"
	"\tlog 1010 step 0\n"
	"\tplace npc _gate_ at _inn_\n"
	"\tplace item _gem_ at _ruin_\n"
	"\tplace foe _ghoul_ at _ruin_\n"
	"\tpc at _ruin_ set _there_\n"
	"\n"
	"variable _there_\n"
	"\n"
	"_slain_ task:\n"
	"\tkilled 1 _ghoul_\n"
	"\n"
	"_met_ task:\n"
	"\tclicked npc _gate_\n"
	"\n"
	"_done_ task:\n"
	"\ttoting _gem_ and _gate_ clicked saying 1011\n"
	"\tend quest\n";

void
lf_tm7_write_certify_pack(const gchar *dir)
{
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	lf_tm7_write_story_pack(dir);
	path = g_build_filename(dir, "Quests", LF_TM7_CERT_QUEST ".txt", NULL);
	g_assert_true(g_file_set_contents(path, certify_quest, -1, &error));
	g_assert_no_error(error);
}
