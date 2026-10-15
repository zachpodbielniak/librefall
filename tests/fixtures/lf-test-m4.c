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
