/*
 * lf-test-qbn.h - synthetic quest files (QBN logic, QRC text)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * An invented quest, laid out the way the classic compiler lays out
 * real ones (items, places, persons, clocks, states, foes, actions,
 * then the optional symbol table):
 *
 *   items    0 "letter"  kind 0, group 9, subgroup 5, used 1001
 *            1 "gold"    kind 2, max 75, min 30
 *   persons  0 "contact" remote (1), face 4, group -3, subgroup 1,
 *                        info 1002, rumors 1003
 *   places   0 "cave"    remote (2), p1 1, p2 -1, p3 0, unknown 0x1234
 *   clocks   0 "timer"   flags 0x11, type 2, 60..120 minutes, links 3/4
 *   foes     0 "bandit"  type 129, count 2
 *   states   0 "timer"   1 "done" (global 7)   2 "met"
 *   actions  0 start-timer      none, clock 0
 *            1 place-foe        none, foe 0, place 0
 *            2 clicked-npc      state 2, person 0      message 1001
 *            3 when-and         state 1, 2, not 0, end, end
 *            4 give-pc          state 1, item 1, none x3
 *            5 log              none, 1000, 0
 *            6 clear            state 1, state 2 (two arguments)
 *            7 end-quest        state 1
 *   symbols  (optional) letter, gold, contact, cave, timer (clock),
 *            bandit, timer (state), done, met, then the terminator
 *
 * The QRC holds messages 1000, 1001, 1001 again (a duplicate id), 1002
 * and 1003, with one slack byte between the index and the first
 * message.  Message 1002 names "_contact_", "__cave_" and "=timer_".
 */

#ifndef LF_TEST_QBN_H
#define LF_TEST_QBN_H

#include <librefall.h>

G_BEGIN_DECLS

/* the offset of each section in the uncorrupted fixture */
#define LF_TQ_ITEMS_OFFSET    (60)
#define LF_TQ_PLACES_OFFSET   (60 + 2 * 19)
#define LF_TQ_PERSONS_OFFSET  (LF_TQ_PLACES_OFFSET + 24)
#define LF_TQ_CLOCKS_OFFSET   (LF_TQ_PERSONS_OFFSET + 20)
#define LF_TQ_STATES_OFFSET   (LF_TQ_CLOCKS_OFFSET + 33)
#define LF_TQ_FOES_OFFSET     (LF_TQ_STATES_OFFSET + 3 * 8)
#define LF_TQ_ACTIONS_OFFSET  (LF_TQ_FOES_OFFSET + 14)
#define LF_TQ_SYMBOLS_OFFSET  (LF_TQ_ACTIONS_OFFSET + 8 * 87)
#define LF_TQ_ACTION_COUNT    (8)
#define LF_TQ_SYMBOL_COUNT    (9)

typedef enum {
	LF_TQ_CORRUPT_NONE,
	/* still loads, with one anomaly */
	LF_TQ_CORRUPT_UNKNOWN_OPCODE,     /* action 7 opcode 0x10 */
	LF_TQ_CORRUPT_ARG_KIND,           /* action 0 argument 1 names item 0 */
	LF_TQ_CORRUPT_ARG_INVALID,        /* action 0 argument 1 names section 5 */
	LF_TQ_CORRUPT_ARG_COUNT,          /* action 6 (clear) has 1 argument */
	LF_TQ_CORRUPT_DANGLING,           /* action 1 names foe 5 */
	LF_TQ_CORRUPT_INCONSISTENT,       /* action 1 foe argument section word 3 */
	LF_TQ_CORRUPT_RESERVED,           /* item 0 reserved word 1 */
	LF_TQ_CORRUPT_RECORD_INDEX,       /* state 2 stores index 9 */
	LF_TQ_CORRUPT_TRAILING,           /* two bytes after the last section */
	LF_TQ_CORRUPT_SYMBOL_HASH,        /* symbol "met" spelled "mat" (symbols only) */
	/* fails to load */
	LF_TQ_CORRUPT_UNUSED_SECTION,     /* section 1 has one record */
	LF_TQ_CORRUPT_PAST_END,           /* action count one too many */
	LF_TQ_CORRUPT_ARGS_ZERO,          /* action 0 has 0 arguments */
	LF_TQ_CORRUPT_ARGS_SIX,           /* action 0 has 6 arguments */
	LF_TQ_CORRUPT_OVERLAP,            /* states start inside the clocks */
	LF_TQ_CORRUPT_SYMBOLS_UNTERMINATED, /* no terminator (symbols only) */
	LF_TQ_CORRUPT_SYMBOLS_OFFSET      /* symbol table offset past the end */
} LfTqCorrupt;

/*
 * lf_tq_qbn:
 * The fixture QBN, with or without its symbol table, damaged as
 * @corrupt says.
 */
GBytes *
lf_tq_qbn(
	gboolean     symbols,
	LfTqCorrupt  corrupt
);

/* the fixture QRC */
GBytes *
lf_tq_qrc(void);

/*
 * lf_tq_qbn_semantics:
 * M7 integration: a second invented quest for the classic encodings the
 * QBN front end reads as Template does:
 *
 *   persons  0 "ruler"   remote, group -8 (an individual at home), 382
 *   states   0 "lvl"  1 "a"  2 "b"  3 "watched"  4 "target"  5 global 1
 *   actions  0 level-completed  state 0, 3
 *            1 when-and         state 1, state 0         (reads lvl)
 *            2 level-completed  state 0, 5               (lvl again)
 *            3 when-and         state 2, state 0         (the second lvl)
 *            4 mute-npc         not state 3, person 0    (until watched)
 *            5 clicked-npc      not state 4, person 0    (clears target)
 *            6 when-and         state 5, state 1         (global 1)
 *            7 end-quest        state 5
 *
 * Named "S0000015" the global's records move to "S.13" (the errata).
 */
GBytes *
lf_tq_qbn_semantics(void);

G_END_DECLS

#endif /* LF_TEST_QBN_H */
