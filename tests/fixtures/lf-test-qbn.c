/*
 * lf-test-qbn.c - synthetic quest files (QBN logic, QRC text)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The quest is described in lf-test-qbn.h.  All names and text are
 * invented; nothing comes from the game data.  The symbol hash is
 * recomputed here independently of lf_qbn_hash_symbol() so the tests
 * check the library against the documented algorithm.
 */

#include <librefall.h>
#include "fixtures/lf-test-qbn.h"
#include "fixtures/lf-test-writer.h"

#include <string.h>

#define CONSTANT_POINTER (0x12345678u)

/* the documented hash: h = h * 2 + c */
static guint32
fixture_hash(const gchar *name)
{
	guint32 h;

	h = 0;
	for (; *name != '\0'; name++)
		h = h * 2u + (guint32)(guint8)*name;
	return h;
}

/* a 15-byte reference argument; @raw_section overrides the section word */
static void
arg_ref_raw(
	GByteArray *b,
	gboolean    negated,
	guint       section,
	guint       record,
	guint       raw_section
){
	lf_tw_u8(b, negated ? 1 : 0);
	lf_tw_u32(b, (guint32)(section << 8 | record));
	lf_tw_u16(b, (guint16)raw_section);
	lf_tw_i32(b, (gint32)(gint8)(guint8)record);
	lf_tw_u32(b, 0xdeadbeefu);   /* object pointer residue */
}

static void
arg_ref(
	GByteArray *b,
	gboolean    negated,
	guint       section,
	guint       record
){
	arg_ref_raw(b, negated, section, record, section);
}

static void
arg_const(
	GByteArray *b,
	gint32      value
){
	lf_tw_u8(b, 0);
	lf_tw_u32(b, CONSTANT_POINTER);
	lf_tw_u16(b, 0);
	lf_tw_i32(b, value);
	lf_tw_u32(b, 0);
}

/* unused argument slots: compiler residue */
static void
arg_residue(
	GByteArray *b,
	guint       n
){
	guint i;

	for (i = 0; i < n; i++)
		arg_ref(b, FALSE, 9, 0x42);
}

static void
action_head(
	GByteArray *b,
	guint       opcode,
	guint       n_args
){
	lf_tw_u16(b, (guint16)opcode);
	lf_tw_u16(b, 0);
	lf_tw_u16(b, (guint16)n_args);
}

static void
action_tail(
	GByteArray *b,
	guint       message
){
	lf_tw_u16(b, (guint16)message);
	lf_tw_u32(b, 6);
}

static void
write_symbol(
	GByteArray  *b,
	const gchar *name,
	guint        section,
	guint        record
){
	lf_tw_fixed(b, name, 20);
	lf_tw_u8(b, (guint8)section);
	lf_tw_u16(b, (guint16)record);
	lf_tw_u32(b, 0);
}

static void
write_actions(
	GByteArray  *b,
	LfTqCorrupt  corrupt
){
	guint n;

	/* 0 start-timer: none, clock 0 */
	n = 2;
	if (corrupt == LF_TQ_CORRUPT_ARGS_ZERO)
		n = 0;
	else if (corrupt == LF_TQ_CORRUPT_ARGS_SIX)
		n = 6;
	action_head(b, 0x0c, n);
	arg_ref(b, FALSE, 9, 0xff);
	if (corrupt == LF_TQ_CORRUPT_ARG_KIND)
		arg_ref(b, FALSE, 0, 0);
	else if (corrupt == LF_TQ_CORRUPT_ARG_INVALID)
		arg_ref(b, FALSE, 5, 0);
	else
		arg_ref(b, FALSE, 6, 0);
	arg_residue(b, 3);
	action_tail(b, 0xffff);

	/* 1 place-foe: none, foe 0, place 0 */
	action_head(b, 0x16, 3);
	arg_ref(b, FALSE, 9, 0xff);
	if (corrupt == LF_TQ_CORRUPT_DANGLING)
		arg_ref(b, FALSE, 7, 5);
	else if (corrupt == LF_TQ_CORRUPT_INCONSISTENT)
		arg_ref_raw(b, FALSE, 7, 0, 3);
	else
		arg_ref(b, FALSE, 7, 0);
	arg_ref(b, FALSE, 4, 0);
	arg_residue(b, 2);
	action_tail(b, 0xffff);

	/* 2 clicked-npc: state 2, person 0, message 1001 */
	action_head(b, 0x1c, 2);
	arg_ref(b, FALSE, 9, 2);
	arg_ref(b, FALSE, 3, 0);
	arg_residue(b, 3);
	action_tail(b, 1001);

	/* 3 when-and: state 1, 2, not 0, end, end */
	action_head(b, 0x34, 5);
	arg_ref(b, FALSE, 9, 1);
	arg_ref(b, FALSE, 9, 2);
	arg_ref(b, TRUE, 9, 0);
	arg_ref(b, FALSE, 9, 0xfe);
	arg_ref(b, FALSE, 9, 0xfe);
	action_tail(b, 0xffff);

	/* 4 give-pc: state 1, item 1, none x3 */
	action_head(b, 0x04, 5);
	arg_ref(b, FALSE, 9, 1);
	arg_ref(b, FALSE, 0, 1);
	arg_ref(b, FALSE, 0, 0xff);
	arg_ref(b, FALSE, 0, 0xff);
	arg_ref(b, FALSE, 0, 0xff);
	action_tail(b, 0xffff);

	/* 5 log: none, 1000, 0 */
	action_head(b, 0x17, 3);
	arg_ref(b, FALSE, 9, 0xff);
	arg_const(b, 1000);
	arg_const(b, 0);
	arg_residue(b, 2);
	action_tail(b, 0xffff);

	/* 6 clear: state 1, state 2 */
	action_head(b, 0x07, corrupt == LF_TQ_CORRUPT_ARG_COUNT ? 1 : 2);
	arg_ref(b, FALSE, 9, 1);
	arg_ref(b, FALSE, 9, 2);
	arg_residue(b, 3);
	action_tail(b, 0xffff);

	/* 7 end-quest: state 1 */
	action_head(b, corrupt == LF_TQ_CORRUPT_UNKNOWN_OPCODE ? 0x10 : 0x06, 1);
	arg_ref(b, FALSE, 9, 1);
	arg_residue(b, 4);
	action_tail(b, 0xffff);
}

GBytes *
lf_tq_qbn(
	gboolean     symbols,
	LfTqCorrupt  corrupt
){
	GByteArray *b;
	guint16 counts[10];
	guint16 offsets[11];
	guint i;

	b = g_byte_array_new();
	memset(counts, 0, sizeof(counts));
	memset(offsets, 0, sizeof(offsets));
	lf_tw_zeros(b, 60);

	/* items */
	offsets[0] = (guint16)b->len;
	counts[0] = 2;
	lf_tw_u16(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_u16(b, 9);
	lf_tw_u16(b, 5);
	lf_tw_u32(b, fixture_hash("letter"));
	lf_tw_u32(b, corrupt == LF_TQ_CORRUPT_RESERVED ? 1 : 0);
	lf_tw_u16(b, 0);
	lf_tw_u16(b, 1001);
	lf_tw_u16(b, 1);
	lf_tw_u8(b, 2);
	lf_tw_u16(b, 75);
	lf_tw_u16(b, 30);
	lf_tw_u32(b, fixture_hash("gold"));
	lf_tw_u32(b, 0);
	lf_tw_u16(b, 0);
	lf_tw_u16(b, 0);

	/* places */
	offsets[4] = (guint16)b->len;
	counts[4] = 1;
	lf_tw_u16(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_u8(b, 2);
	lf_tw_u16(b, 1);
	lf_tw_i16(b, -1);
	lf_tw_i16(b, 0);
	lf_tw_u16(b, 0x1234);
	lf_tw_u32(b, fixture_hash("cave"));
	lf_tw_u32(b, 0);
	lf_tw_u16(b, 0);
	lf_tw_u16(b, 0);

	/* persons */
	offsets[3] = (guint16)b->len;
	counts[3] = 1;
	lf_tw_u16(b, 0);
	lf_tw_u8(b, 1);
	lf_tw_u8(b, 4);
	lf_tw_i16(b, -3);
	lf_tw_u16(b, 1);
	lf_tw_u32(b, fixture_hash("contact"));
	lf_tw_u32(b, 0);
	lf_tw_u16(b, 1002);
	lf_tw_u16(b, 1003);

	/* clocks */
	offsets[6] = (guint16)b->len;
	counts[6] = 1;
	lf_tw_u16(b, 0);
	lf_tw_u16(b, 0x11);
	lf_tw_u8(b, 2);
	lf_tw_i32(b, 60);
	lf_tw_i32(b, 120);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_i32(b, 3);
	lf_tw_i32(b, 4);
	lf_tw_u32(b, fixture_hash("timer"));

	/* states */
	offsets[9] = (guint16)(corrupt == LF_TQ_CORRUPT_OVERLAP ? b->len - 4 : b->len);
	counts[9] = 3;
	lf_tw_u16(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_u32(b, fixture_hash("timer"));
	lf_tw_u16(b, 1);
	lf_tw_u8(b, 1);
	lf_tw_u8(b, 7);
	lf_tw_u32(b, fixture_hash("done"));
	lf_tw_u16(b, corrupt == LF_TQ_CORRUPT_RECORD_INDEX ? 9 : 2);
	lf_tw_u8(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_u32(b, fixture_hash("met"));

	/* foes */
	offsets[7] = (guint16)b->len;
	counts[7] = 1;
	lf_tw_u8(b, 0);
	lf_tw_u16(b, 0);
	lf_tw_u8(b, 129);
	lf_tw_u16(b, 2);
	lf_tw_u32(b, fixture_hash("bandit"));
	lf_tw_u32(b, 0);

	/* actions */
	offsets[8] = (guint16)b->len;
	counts[8] = LF_TQ_ACTION_COUNT;
	write_actions(b, corrupt);
	if (corrupt == LF_TQ_CORRUPT_PAST_END)
		counts[8]++;

	/* symbols */
	if (symbols) {
		offsets[10] = (guint16)(corrupt == LF_TQ_CORRUPT_SYMBOLS_OFFSET ? 0xfff0 : b->len);
		write_symbol(b, "letter", 0, 0);
		write_symbol(b, "gold", 0, 1);
		write_symbol(b, "contact", 3, 0);
		write_symbol(b, "cave", 4, 0);
		write_symbol(b, "timer", 6, 0);
		write_symbol(b, "bandit", 7, 0);
		write_symbol(b, "timer", 9, 0);
		write_symbol(b, "done", 9, 1);
		write_symbol(b, corrupt == LF_TQ_CORRUPT_SYMBOL_HASH ? "mat" : "met", 9, 2);
		if (corrupt != LF_TQ_CORRUPT_SYMBOLS_UNTERMINATED) {
			/* the terminator: empty name, residue after it */
			lf_tw_zeros(b, 1);
			lf_tw_fixed(b, "residue", 19);
			lf_tw_u8(b, 9);
			lf_tw_u16(b, 4);
			lf_tw_u32(b, 0);
		}
	}
	if (corrupt == LF_TQ_CORRUPT_TRAILING)
		lf_tw_zeros(b, 2);

	if (corrupt == LF_TQ_CORRUPT_UNUSED_SECTION) {
		counts[1] = 1;
		offsets[1] = LF_TQ_ITEMS_OFFSET;
	}

	/* header */
	b->data[15] = symbols ? 1 : 0;
	for (i = 0; i < 10; i++)
		lf_tw_patch_u16(b, 16 + 2 * i, counts[i]);
	for (i = 0; i < 11; i++)
		lf_tw_patch_u16(b, 36 + 2 * i, offsets[i]);
	return g_byte_array_free_to_bytes(b);
}

/* one message: text, then the 0xfe terminator */
static void
write_message(
	GByteArray  *b,
	const gchar *text
){
	lf_tw_bytes(b, text, strlen(text));
	lf_tw_u8(b, 0xfe);
}

GBytes *
lf_tq_qrc(void)
{
	static const guint ids[] = { 1000, 1001, 1001, 1002, 1003 };
	GByteArray *b;
	gsize offsets[5];
	guint i;

	b = g_byte_array_new();
	lf_tw_u16(b, (guint16)(6 * (G_N_ELEMENTS(ids) + 1)));
	lf_tw_zeros(b, 6 * (G_N_ELEMENTS(ids) + 1));
	lf_tw_u8(b, 0x20);   /* one slack byte before the first message */

	offsets[0] = b->len;
	write_message(b, "Find the letter.\xfd");
	offsets[1] = b->len;
	write_message(b, "Thank you.\xfc" "Go now.");
	offsets[2] = b->len;
	write_message(b, "A second copy.");
	offsets[3] = b->len;
	write_message(b, "Ask _contact_ in __cave_ for =timer_ days, %pcn.\xff"
	              "Or _contact_ again.");
	offsets[4] = b->len;
	write_message(b, "");

	for (i = 0; i < G_N_ELEMENTS(ids); i++) {
		lf_tw_patch_u16(b, 2 + 6 * i, (guint16)ids[i]);
		lf_tw_patch_u32(b, 2 + 6 * i + 2, (guint32)offsets[i]);
	}
	lf_tw_patch_u16(b, 2 + 6 * G_N_ELEMENTS(ids), 0xffff);
	lf_tw_patch_u32(b, 2 + 6 * G_N_ELEMENTS(ids) + 2, b->len);
	return g_byte_array_free_to_bytes(b);
}

/*
 * lf_tq_qbn_semantics:
 * M7 integration: the classic encodings the QBN front end reads as
 * Template does (see lf-test-qbn.h).
 */
GBytes *
lf_tq_qbn_semantics(void)
{
	GByteArray *b;
	guint16 counts[10];
	guint16 offsets[11];
	guint i;

	b = g_byte_array_new();
	memset(counts, 0, sizeof(counts));
	memset(offsets, 0, sizeof(offsets));
	lf_tw_zeros(b, 60);

	/* persons: 0 "ruler", remote, face 0, group -8 (at home), faction 382 */
	offsets[3] = (guint16)b->len;
	counts[3] = 1;
	lf_tw_u16(b, 0);
	lf_tw_u8(b, 1);
	lf_tw_u8(b, 0);
	lf_tw_i16(b, -8);
	lf_tw_u16(b, 382);
	lf_tw_u32(b, fixture_hash("ruler"));
	lf_tw_u32(b, 0);
	lf_tw_u16(b, 0);
	lf_tw_u16(b, 0);

	/* states: 0 lvl, 1 a, 2 b, 3 watched, 4 target, 5 global 1 */
	offsets[9] = (guint16)b->len;
	counts[9] = 6;
	for (i = 0; i < 6; i++) {
		static const gchar *const names[] = { "lvl", "a", "b", "watched", "target", "won" };

		lf_tw_u16(b, (guint16)i);
		lf_tw_u8(b, i == 5 ? 1 : 0);
		lf_tw_u8(b, i == 5 ? 1 : 0);
		lf_tw_u32(b, fixture_hash(names[i]));
	}

	/* actions */
	offsets[8] = (guint16)b->len;
	counts[8] = 8;
	/* 0 level-completed: state 0, 3 */
	action_head(b, 0x4d, 2);
	arg_ref(b, FALSE, 9, 0);
	arg_const(b, 3);
	arg_residue(b, 3);
	action_tail(b, 0xffff);
	/* 1 when-and: state 1, state 0 */
	action_head(b, 0x34, 5);
	arg_ref(b, FALSE, 9, 1);
	arg_ref(b, FALSE, 9, 0);
	arg_ref(b, FALSE, 9, 0xfe);
	arg_ref(b, FALSE, 9, 0xfe);
	arg_ref(b, FALSE, 9, 0xfe);
	action_tail(b, 0xffff);
	/* 2 level-completed: state 0 again, 5 */
	action_head(b, 0x4d, 2);
	arg_ref(b, FALSE, 9, 0);
	arg_const(b, 5);
	arg_residue(b, 3);
	action_tail(b, 0xffff);
	/* 3 when-and: state 2, state 0 */
	action_head(b, 0x34, 5);
	arg_ref(b, FALSE, 9, 2);
	arg_ref(b, FALSE, 9, 0);
	arg_ref(b, FALSE, 9, 0xfe);
	arg_ref(b, FALSE, 9, 0xfe);
	arg_ref(b, FALSE, 9, 0xfe);
	action_tail(b, 0xffff);
	/* 4 mute-npc: not state 3, person 0 */
	action_head(b, 0x52, 2);
	arg_ref(b, TRUE, 9, 3);
	arg_ref(b, FALSE, 3, 0);
	arg_residue(b, 3);
	action_tail(b, 0xffff);
	/* 5 clicked-npc: not state 4, person 0 */
	action_head(b, 0x1c, 2);
	arg_ref(b, TRUE, 9, 4);
	arg_ref(b, FALSE, 3, 0);
	arg_residue(b, 3);
	action_tail(b, 0xffff);
	/* 6 when-and: state 5 (global 1), state 1 */
	action_head(b, 0x34, 5);
	arg_ref(b, FALSE, 9, 5);
	arg_ref(b, FALSE, 9, 1);
	arg_ref(b, FALSE, 9, 0xfe);
	arg_ref(b, FALSE, 9, 0xfe);
	arg_ref(b, FALSE, 9, 0xfe);
	action_tail(b, 0xffff);
	/* 7 end-quest: state 5 */
	action_head(b, 0x06, 1);
	arg_ref(b, FALSE, 9, 5);
	arg_residue(b, 4);
	action_tail(b, 0xffff);

	/* header (no symbol table) */
	b->data[15] = 0;
	for (i = 0; i < 10; i++)
		lf_tw_patch_u16(b, 16 + 2 * i, counts[i]);
	for (i = 0; i < 11; i++)
		lf_tw_patch_u16(b, 36 + 2 * i, offsets[i]);
	return g_byte_array_free_to_bytes(b);
}
