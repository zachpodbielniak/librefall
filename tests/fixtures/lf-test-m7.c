/*
 * lf-test-m7.c - shared fixtures of the M7 contract and units
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-test-m7.h.  Invented text only.
 */

#include "fixtures/lf-test-m7.h"
#include "fixtures/lf-test-m6.h"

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
	  "TestEndingG task:\n"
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
	"Person _stranger_ group Innkeeper female local\n"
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
