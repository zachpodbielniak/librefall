/*
 * lf-test-m4.c - synthetic M4 game data: BIOG, NAMEGEN, MIDI.BSA, VID
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-test-m4.h.  Layouts follow the lane readers' own tests
 * (test-formats-tables.c, test-formats-media.c).
 */

#include <librefall.h>
#include "fixtures/lf-test-m4.h"
#include "fixtures/lf-test-writer.h"

#include <string.h>

gchar *
lf_tm4_biog(guint class_index)
{
	GString *s;
	guint i;

	s = g_string_new(NULL);
	g_string_append_printf(s, "1.\tWhat did class %u keep\r\n\tin its pocket?\r\n", class_index);
	g_string_append(s,
		"a.\tA coin\r\n"
		"\tGP + 100\r\n"
		"b.\tA letter\r\n"
		"\tr2 +10\r\n"
		"\r\n");
	for (i = 2; i <= LF_BIOG_QUESTION_COUNT; i++) {
		g_string_append_printf(s, "%u.\tInvented question %u?\r\n"
		                          "a.\tFirst answer\r\n"
		                          "\t%u +2\r\n"
		                          "b.\tSecond answer\r\n"
		                          "\t%u +3\r\n"
		                          "\r\n", i, i, i % 35, (i + 7) % 35);
	}
	g_string_append_c(s, 0x1a);
	return g_string_free(s, FALSE);
}

GBytes *
lf_tm4_namegen(void)
{
	GByteArray *b;
	guint32 base;
	guint bank;
	guint set;
	guint part;

	b = g_byte_array_new();
	lf_tw_zeros(b, LF_NAME_BANK_COUNT * LF_NAMEGEN_SETS_PER_BANK * 8);
	base = (guint32)b->len;
	for (bank = 0; bank < LF_NAME_BANK_COUNT; bank++) {
		for (set = 0; set < LF_NAMEGEN_SETS_PER_BANK; set++) {
			guint index;

			/* per bank: six offsets, then six counts */
			index = bank * LF_NAMEGEN_SETS_PER_BANK + set;
			lf_tw_patch_u32(b, bank * 48 + set * 4, base + index * 2 * LF_NAMEGEN_PART_SIZE);
			lf_tw_patch_u32(b, bank * 48 + 24 + set * 4, 2);
		}
	}
	for (part = 0; part < LF_NAME_BANK_COUNT * LF_NAMEGEN_SETS_PER_BANK * 2; part++) {
		gchar text[3];

		text[0] = (gchar)('A' + (part % 11));
		text[1] = (gchar)('b' + (part % 11));
		text[2] = '\0';
		lf_tw_fixed(b, text, LF_NAMEGEN_PART_SIZE);
	}
	return g_byte_array_free_to_bytes(b);
}

GBytes *
lf_tm4_hmi(
	guint notes,
	guint program
){
	GByteArray *t;
	GBytes *tracks[1];
	GBytes *song;
	const guint8 loop_start[] = { 0xFE, 0x14, 0xFF, 0xFF };
	const guint8 loop_end[] = { 0xFE, 0x15, 0x80, 0x01, 0xBE, 0, 0, 0 };
	const guint8 eot[] = { 0xFF, 0x2F, 0x00 };
	guint i;

	t = g_byte_array_new();
	lf_tw_vlq(t, 0);
	lf_tw_bytes(t, loop_start, sizeof(loop_start));
	lf_tw_vlq(t, 0);
	lf_tw_u8(t, 0xC0);
	lf_tw_u8(t, (guint8)(program & 0x7f));
	for (i = 0; i < notes; i++) {
		/* HMI notes carry their length after the velocity */
		lf_tw_vlq(t, i == 0 ? 0 : 30);
		lf_tw_u8(t, 0x90);
		lf_tw_u8(t, (guint8)(60 + (i % 12)));
		lf_tw_u8(t, 100);
		lf_tw_vlq(t, 30);
	}
	lf_tw_vlq(t, 30);
	lf_tw_bytes(t, loop_end, sizeof(loop_end));
	lf_tw_vlq(t, 0);
	lf_tw_bytes(t, eot, sizeof(eot));

	tracks[0] = g_byte_array_free_to_bytes(t);
	song = lf_tw_hmi_song(120, 1, tracks);
	g_bytes_unref(tracks[0]);
	return song;
}

GBytes *
lf_tm4_midi_bsa(void)
{
	gchar *names[LF_TM4_SONG_COUNT];
	GBytes *records[LF_TM4_SONG_COUNT];
	GBytes *bsa;
	guint i;

	for (i = 0; i < LF_TM4_SONG_COUNT; i++) {
		names[i] = g_strdup_printf("%02u.HMI", i);
		records[i] = lf_tm4_hmi(4 + i, 16 * i);
	}
	bsa = lf_tw_bsa_names(LF_TM4_SONG_COUNT, (const gchar * const *)names, records);
	for (i = 0; i < LF_TM4_SONG_COUNT; i++) {
		g_free(names[i]);
		g_bytes_unref(records[i]);
	}
	return bsa;
}

GBytes *
lf_tm4_vid(void)
{
	GByteArray *b;
	guint8 audio[] = { 0x80, 0x90, 0x70 };
	guint i;

	b = g_byte_array_new();
	lf_tw_vid_header(b, LF_TM4_VID_FRAMES, LF_TM4_VID_WIDTH, LF_TM4_VID_HEIGHT, 4);

	/* audio start block: 3 samples at 11025 Hz */
	lf_tw_u8(b, 124);
	lf_tw_u16(b, 0);
	lf_tw_u8(b, 166);
	lf_tw_u16(b, sizeof(audio));
	lf_tw_bytes(b, audio, sizeof(audio));

	/* key frames: a run of 4 and a run of 4 (8 pixels), then the
	 * terminator byte the decoder reads as a null block */
	for (i = 0; i < LF_TM4_VID_FRAMES; i++) {
		guint8 key[] = { 0x84, 0, 0x84, 0 };

		key[1] = (guint8)(i + 1);
		key[3] = (guint8)(i + 1);
		lf_tw_u8(b, 3);
		lf_tw_u16(b, sizeof(key));
		lf_tw_bytes(b, key, sizeof(key));
		lf_tw_u8(b, 0);
	}

	lf_tw_u8(b, 20);
	return g_byte_array_free_to_bytes(b);
}

static void
write_data(
	const gchar  *dir,
	const gchar  *name,
	gconstpointer data,
	gsize         size
){
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	path = g_build_filename(dir, name, NULL);
	g_file_set_contents(path, (const gchar *)data, (gssize)size, &error);
	g_assert_no_error(error);
}

void
lf_tm4_add_m4_data(const gchar *arena2)
{
	g_autoptr(GBytes) namegen = NULL;
	g_autoptr(GBytes) midi = NULL;
	g_autoptr(GBytes) vid = NULL;
	guint i;

	for (i = 0; i < 18; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *text = NULL;

		name = lf_biog_file_get_filename(i, 0);
		text = lf_tm4_biog(i);
		write_data(arena2, name, text, strlen(text));
	}
	namegen = lf_tm4_namegen();
	write_data(arena2, "NAMEGEN.DAT", g_bytes_get_data(namegen, NULL), g_bytes_get_size(namegen));
	midi = lf_tm4_midi_bsa();
	write_data(arena2, "MIDI.BSA", g_bytes_get_data(midi, NULL), g_bytes_get_size(midi));
	vid = lf_tm4_vid();
	write_data(arena2, "ANIM0000.VID", g_bytes_get_data(vid, NULL), g_bytes_get_size(vid));
}

/* ------------------------------------------------------------------ */
/* character creation (U4.2)                                           */
/* ------------------------------------------------------------------ */

#include "fixtures/lf-test-m3.h"

/* Daggerfall Unity's answer table (CreateCharClassQuestions.answerTable) */
static const guint8 tm4_answers[120] = {
	0, 2, 1, 0, 2, 1, 0, 1, 2, 2, 0, 1, 0, 1, 2, 1, 0, 2, 0, 1, 2, 2, 0, 1,
	0, 2, 1, 0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 2, 1, 0, 1, 2, 1, 0, 2, 1, 2, 0,
	2, 0, 1, 1, 0, 2, 0, 1, 2, 2, 0, 1, 1, 0, 2, 0, 1, 2, 0, 2, 1, 2, 1, 0,
	1, 0, 2, 0, 2, 1, 2, 1, 0, 2, 0, 1, 2, 1, 0, 2, 1, 0, 2, 0, 1, 1, 0, 2,
	0, 2, 1, 2, 1, 0, 1, 2, 0, 2, 0, 1, 2, 0, 1, 1, 2, 0, 0, 1, 2, 1, 2, 0
};

/* one TEXT.RSC record: id and its bytes (0xfc separates lines) */
typedef struct {
	guint16  id;
	GString *text;
} TmRecord;

static gint
compare_records(
	gconstpointer a,
	gconstpointer b
){
	return (gint)((const TmRecord *)a)->id - (gint)((const TmRecord *)b)->id;
}

static void
add_record(
	GArray      *records,
	guint16      id,
	const gchar *text
){
	TmRecord record;

	record.id = id;
	record.text = g_string_new(text);
	g_array_append_val(records, record);
}

GBytes *
lf_tm4_text_rsc(void)
{
	g_autoptr(GArray) records = NULL;
	GByteArray *b;
	GString *questions;
	guint32 offset;
	guint i;

	records = g_array_new(FALSE, FALSE, sizeof(TmRecord));

	/* --- the 40 class questions, one record, "{N." starting each --- */
	questions = g_string_new(NULL);
	for (i = 1; i <= 40; i++)
		g_string_append_printf(questions,
			"{%u.   Invented class question %u, which goes on\xfc"
			"    over a second line. Do you:\xfc"
			" a) take the first way?\xfc"
			" b) take the second way?\xfc"
			" c) take the third way?\xfc", i, i);
	g_string_append(questions, " {");
	add_record(records, LF_TM4_TEXT_QUESTIONS, questions->str);
	g_string_free(questions, TRUE);

	/* --- descriptions, notes and backstories --- */
	for (i = 0; i < 8; i++) {
		g_autofree gchar *text = g_strdup_printf("Invented race description %u.", i);

		add_record(records, (guint16)(LF_TM4_TEXT_RACE_BASE + i), text);
	}
	for (i = 0; i < 18; i++) {
		g_autofree gchar *text = g_strdup_printf("Invented class description %u.", i);
		g_autofree gchar *story = g_strdup_printf("Story %u: %%ra of %%hpn.\xfc\xfc"
		                                          "You %%q1 and %%q1a.\xfc" "Friend: %%bn.", i);

		add_record(records, (guint16)(LF_TM4_TEXT_CLASS_BASE + i), text);
		add_record(records, (guint16)(LF_TM4_TEXT_BACKSTORY + i), story);
	}
	add_record(records, 14, "Invented: spend every bonus point.");
	add_record(records, 35, "Commoners %r1, merchants %r2, scholars %r3,\xfcnobility %r4, "
	                        "underworld %r5.");
	add_record(records, 300, "Invented: pick all skills.");
	add_record(records, 301, "Invented: name the class.");
	add_record(records, 302, "Invented: spread the points.");
	add_record(records, 303, "Invented: balance the reputation.");
	add_record(records, 306, "Invented: the dagger is red.");
	add_record(records, 307, "Invented reflexes note.");
	add_record(records, 2200, "Invented gender prompt.");
	add_record(records, 2400, "Invented custom class help.");
	add_record(records, LF_TM4_TEXT_ANSWER_A, "found a coin");
	add_record(records, LF_TM4_TEXT_ANSWER_B, "kept it");
	add_record(records, LF_TM4_TEXT_CUSTOM, "Own story of %ra: %q1.");
	g_array_sort(records, compare_records);

	/* --- header: (id, offset) per record and the 0xffff end --- */
	b = g_byte_array_new();
	lf_tw_u16(b, (guint16)((records->len + 1) * 6));
	offset = 2 + (records->len + 1) * 6;
	for (i = 0; i < records->len; i++) {
		TmRecord *record;

		record = &g_array_index(records, TmRecord, i);
		lf_tw_u16(b, record->id);
		lf_tw_u32(b, offset);
		offset += (guint32)record->text->len + 1;
	}
	lf_tw_u16(b, 0xffff);
	lf_tw_u32(b, 0);
	for (i = 0; i < records->len; i++) {
		TmRecord *record;

		record = &g_array_index(records, TmRecord, i);
		lf_tw_bytes(b, record->text->str, record->text->len);
		lf_tw_u8(b, 0xfe);
		g_string_free(record->text, TRUE);
	}
	return g_byte_array_free_to_bytes(b);
}

gchar *
lf_tm4_biog_rich(void)
{
	GString *s;
	guint i;

	s = g_string_new("#5100\r\n");
	g_string_append(s,
		"1.\tWhat lay in the invented chest?\r\n"
		"a.\tA coin\r\n"
		"\t#5001\r\n"
		"\t!5002\r\n"
		"\tGP + 100\r\n"
		"\tIT 3 0 1\r\n"
		"\tRP 5\r\n"
		"b.\tNothing\r\n"
		"\tGP -1000\r\n"
		"\r\n"
		"2.\tWho taught you?\r\n"
		"a.\tA scholar\r\n"
		"\tr1 +5\r\n"
		"\trf12 +5\r\n"
		"\tFT 3\r\n"
		"\tMR 2\r\n"
		"\tTH 4\r\n"
		"\tRD 1\r\n"
		"\tRR 2\r\n"
		"\tAE 1\r\n"
		"b.\tA thief\r\n"
		"\tr0 -5\r\n"
		"\r\n");
	for (i = 3; i <= LF_BIOG_QUESTION_COUNT; i++)
		g_string_append_printf(s, "%u.\tInvented question %u?\r\n"
		                          "a.\tYes\r\n"
		                          "\t22 +6\r\n"
		                          "b.\tNo\r\n"
		                          "\t23 +3\r\n"
		                          "\r\n", i, i);
	g_string_append_c(s, 0x1a);
	return g_string_free(s, FALSE);
}

GBytes *
lf_tm4_race_map(void)
{
	guint8 *pixels;
	guint x;
	guint y;

	pixels = g_new0(guint8, 320 * 200);
	for (y = 10; y < 200; y++) {
		for (x = 0; x < 320; x++)
			pixels[y * 320 + x] = (guint8)(1 + x / 40);
	}
	return g_bytes_new_take(pixels, 320 * 200);
}

GBytes *
lf_tm4_fall_exe_with_answers(gsize offset)
{
	g_autoptr(GBytes) base = NULL;
	guint8 *data;
	gsize size;

	base = lf_tm_fall_exe();
	data = (guint8 *)g_bytes_unref_to_data(g_steal_pointer(&base), &size);
	g_assert_cmpuint(offset + sizeof(tm4_answers), <=, size);
	memcpy(data + offset, tm4_answers, sizeof(tm4_answers));
	return g_bytes_new_take(data, size);
}

void
lf_tm4_add_chargen_data(const gchar *arena2)
{
	g_autoptr(GBytes) text = NULL;
	g_autoptr(GBytes) map = NULL;
	g_autofree gchar *rich = NULL;

	text = lf_tm4_text_rsc();
	write_data(arena2, "TEXT.RSC", g_bytes_get_data(text, NULL), g_bytes_get_size(text));
	map = lf_tm4_race_map();
	write_data(arena2, "TAMRIEL2.IMG", g_bytes_get_data(map, NULL), g_bytes_get_size(map));
	rich = lf_tm4_biog_rich();
	write_data(arena2, "BIOG01T0.TXT", rich, strlen(rich));
}
