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

/* --- U6.3 (npcs) block --- */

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

/* --- U6.6 (crime) block --- */

/* --- U6.7 (quests) block --- */
