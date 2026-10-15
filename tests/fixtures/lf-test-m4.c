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

#include <math.h>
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

/* --- MIDI.BSA block (U4.4 / U4.5, m4-music) --- */

GBytes *
lf_tm4_hmi_once(
	guint notes,
	guint program
){
	GByteArray *t;
	GBytes *tracks[1];
	GBytes *song;
	const guint8 eot[] = { 0xFF, 0x2F, 0x00 };
	guint i;

	t = g_byte_array_new();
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
	lf_tw_bytes(t, eot, sizeof(eot));

	tracks[0] = g_byte_array_free_to_bytes(t);
	song = lf_tw_hmi_song(120, 1, tracks);
	g_bytes_unref(tracks[0]);
	return song;
}

GBytes *
lf_tm4_midi_bsa_named(
	guint                n,
	const gchar * const *names,
	gboolean             looped
){
	GPtrArray *records;
	GBytes *bsa;
	guint i;

	records = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
	for (i = 0; i < n; i++)
		g_ptr_array_add(records, looped ? lf_tm4_hmi(4 + i, 0) : lf_tm4_hmi_once(4 + i, 0));
	bsa = lf_tw_bsa_names(n, names, (GBytes * const *)records->pdata);
	g_ptr_array_unref(records);
	return bsa;
}

/* SoundFont 2 writer: little-endian fields, RIFF chunks with patched sizes */
static void
sf2_u16(
	GByteArray *b,
	guint       v
){
	guint8 bytes[2];

	bytes[0] = (guint8)(v & 0xff);
	bytes[1] = (guint8)((v >> 8) & 0xff);
	g_byte_array_append(b, bytes, 2);
}

static void
sf2_u32(
	GByteArray *b,
	guint32     v
){
	sf2_u16(b, v & 0xffff);
	sf2_u16(b, (v >> 16) & 0xffff);
}

static void
sf2_name(
	GByteArray  *b,
	const gchar *name,
	guint        size
){
	guint8 field[20];

	memset(field, 0, sizeof(field));
	memcpy(field, name, MIN(strlen(name), (gsize)size));
	g_byte_array_append(b, field, size);
}

/* starts a chunk; returns where its size goes */
static guint
sf2_begin(
	GByteArray  *b,
	const gchar *id,
	const gchar *list_type
){
	guint at;

	g_byte_array_append(b, (const guint8 *)id, 4);
	at = b->len;
	sf2_u32(b, 0);
	if (list_type != NULL)
		g_byte_array_append(b, (const guint8 *)list_type, 4);
	return at;
}

static void
sf2_end(
	GByteArray *b,
	guint       at
){
	guint32 size;

	size = (guint32)(b->len - at - 4);
	b->data[at] = (guint8)(size & 0xff);
	b->data[at + 1] = (guint8)((size >> 8) & 0xff);
	b->data[at + 2] = (guint8)((size >> 16) & 0xff);
	b->data[at + 3] = (guint8)((size >> 24) & 0xff);
}

GBytes *
lf_tm4_sf2(void)
{
	GByteArray *b;
	guint riff;
	guint list;
	guint sub;
	guint i;
	const guint32 period = 441;          /* 100 Hz at 44100 Hz */
	const guint32 n_samples = 441 * 10;

	b = g_byte_array_new();
	riff = sf2_begin(b, "RIFF", "sfbk");

	list = sf2_begin(b, "LIST", "INFO");
	sub = sf2_begin(b, "ifil", NULL);
	sf2_u16(b, 2);
	sf2_u16(b, 1);
	sf2_end(b, sub);
	sf2_end(b, list);

	/* the sine, then the 46 zero samples SoundFont 2 asks for */
	list = sf2_begin(b, "LIST", "sdta");
	sub = sf2_begin(b, "smpl", NULL);
	for (i = 0; i < n_samples; i++) {
		gdouble v;

		v = sin(2.0 * G_PI * (gdouble)(i % period) / (gdouble)period);
		sf2_u16(b, (guint)(guint16)(gint16)(v * 26000.0));
	}
	for (i = 0; i < 46; i++)
		sf2_u16(b, 0);
	sf2_end(b, sub);
	sf2_end(b, list);

	list = sf2_begin(b, "LIST", "pdta");
	sub = sf2_begin(b, "phdr", NULL);
	sf2_name(b, "Sine", 20); sf2_u16(b, 0); sf2_u16(b, 0); sf2_u16(b, 0);
	sf2_u32(b, 0); sf2_u32(b, 0); sf2_u32(b, 0);
	sf2_name(b, "EOP", 20); sf2_u16(b, 0); sf2_u16(b, 0); sf2_u16(b, 1);
	sf2_u32(b, 0); sf2_u32(b, 0); sf2_u32(b, 0);
	sf2_end(b, sub);
	sub = sf2_begin(b, "pbag", NULL);
	sf2_u16(b, 0); sf2_u16(b, 0);
	sf2_u16(b, 1); sf2_u16(b, 0);
	sf2_end(b, sub);
	sub = sf2_begin(b, "pmod", NULL);
	for (i = 0; i < 5; i++)
		sf2_u16(b, 0);
	sf2_end(b, sub);
	sub = sf2_begin(b, "pgen", NULL);
	sf2_u16(b, 41); sf2_u16(b, 0);       /* instrument 0 */
	sf2_u16(b, 0); sf2_u16(b, 0);
	sf2_end(b, sub);
	sub = sf2_begin(b, "inst", NULL);
	sf2_name(b, "SineInst", 20); sf2_u16(b, 0);
	sf2_name(b, "EOI", 20); sf2_u16(b, 1);
	sf2_end(b, sub);
	sub = sf2_begin(b, "ibag", NULL);
	sf2_u16(b, 0); sf2_u16(b, 0);
	sf2_u16(b, 2); sf2_u16(b, 0);
	sf2_end(b, sub);
	sub = sf2_begin(b, "imod", NULL);
	for (i = 0; i < 5; i++)
		sf2_u16(b, 0);
	sf2_end(b, sub);
	sub = sf2_begin(b, "igen", NULL);
	sf2_u16(b, 54); sf2_u16(b, 1);       /* loop the sample */
	sf2_u16(b, 53); sf2_u16(b, 0);       /* sample 0 */
	sf2_u16(b, 0); sf2_u16(b, 0);
	sf2_end(b, sub);
	sub = sf2_begin(b, "shdr", NULL);
	sf2_name(b, "Sine", 20);
	sf2_u32(b, 0); sf2_u32(b, n_samples); sf2_u32(b, 0); sf2_u32(b, n_samples);
	sf2_u32(b, 44100);
	g_byte_array_append(b, (const guint8 *)"\x3c\x00", 2);
	sf2_u16(b, 0); sf2_u16(b, 1);
	sf2_name(b, "EOS", 20);
	for (i = 0; i < 5; i++)
		sf2_u32(b, 0);
	sf2_u16(b, 0); sf2_u16(b, 0); sf2_u16(b, 0);
	sf2_end(b, sub);
	sf2_end(b, list);

	sf2_end(b, riff);
	return g_byte_array_free_to_bytes(b);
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

/* --- U4.8 (m4-video) block --- */

/* an audio block: 124 (start, with the 11025 Hz rate byte) or 125 */
static void
tm4_vid_audio(
	GByteArray *b,
	gboolean    start,
	guint16     length,
	guint8      level
){
	guint i;

	if (start) {
		lf_tw_u8(b, 124);
		lf_tw_u16(b, 0);
		lf_tw_u8(b, 166);
	} else {
		lf_tw_u8(b, 125);
	}
	lf_tw_u16(b, length);
	for (i = 0; i < length; i++)
		lf_tw_u8(b, level);
}

/* a video block: type 3 (key) or 1 (delta), delay 0, RLE payload */
static void
tm4_vid_frame(
	GByteArray   *b,
	guint8        type,
	const guint8 *rle,
	gsize         length
){
	lf_tw_u8(b, type);
	lf_tw_u16(b, 0);
	lf_tw_bytes(b, rle, length);
}

GBytes *
lf_tm4_vid_av(void)
{
	GByteArray *b;
	/* key frames fill the 4 pixels; the 0 after them is a null block */
	static const guint8 key0[] = { 0x84, 1, 0 };
	static const guint8 delta1[] = { 0x01, 2, 0x00 };
	static const guint8 delta2[] = { 0x81, 0x01, 3, 0x00 };
	static const guint8 key3[] = { 0x84, 4, 0 };

	b = g_byte_array_new();
	lf_tw_vid_header(b, LF_TM4_AV_FRAMES, LF_TM4_AV_SIZE, LF_TM4_AV_SIZE, 4);
	tm4_vid_audio(b, TRUE, 1000, 0xC0);
	tm4_vid_frame(b, 3, key0, sizeof(key0));
	tm4_vid_audio(b, FALSE, 800, 0x40);
	tm4_vid_frame(b, 1, delta1, sizeof(delta1));
	tm4_vid_frame(b, 1, delta2, sizeof(delta2));
	tm4_vid_audio(b, FALSE, 2000, 0xA0);
	tm4_vid_audio(b, FALSE, 100, 0x60);
	tm4_vid_frame(b, 3, key3, sizeof(key3));
	tm4_vid_audio(b, FALSE, 50, 0x20);
	lf_tw_u8(b, 20);
	return g_byte_array_free_to_bytes(b);
}

/* one FLC frame with an optional COLOR_256 chunk and a FLI_COPY chunk */
static void
tm4_flc_frame(
	GByteArray   *b,
	gboolean      palette,
	const guint8 *pixels
){
	gsize frame;
	gsize chunk;
	guint i;

	frame = lf_tw_flc_frame_begin(b, 0xF1FA, palette ? 2 : 1);
	if (palette) {
		/* one packet: skip entry 0, set entries 1 and 2 */
		chunk = lf_tw_flc_chunk_begin(b, 4);
		lf_tw_u16(b, 1);
		lf_tw_u8(b, 1);
		lf_tw_u8(b, 2);
		for (i = 1; i <= 6; i++)
			lf_tw_u8(b, (guint8)(i * 40));
		lf_tw_flc_end(b, chunk);
	}
	chunk = lf_tw_flc_chunk_begin(b, 16);
	lf_tw_bytes(b, pixels, (gsize)LF_TM4_AV_SIZE * LF_TM4_AV_SIZE);
	lf_tw_flc_end(b, chunk);
	lf_tw_flc_end(b, frame);
}

GBytes *
lf_tm4_flc(void)
{
	GByteArray *b;
	static const guint8 f0[] = { 1, 1, 1, 1 };
	static const guint8 f1[] = { 2, 2, 2, 2 };
	static const guint8 f2[] = { 1, 2, 1, 2 };

	b = g_byte_array_new();
	lf_tw_flc_header(b, LF_TM4_FLC_FRAMES, LF_TM4_AV_SIZE, LF_TM4_AV_SIZE,
	                 LF_TM4_FLC_DELAY_MS);
	tm4_flc_frame(b, TRUE, f0);
	tm4_flc_frame(b, FALSE, f1);
	tm4_flc_frame(b, FALSE, f2);
	return g_byte_array_free_to_bytes(b);
}

/* --- end of the U4.8 block --- */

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
