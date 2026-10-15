/*
 * lf-test-m4.h - synthetic M4 game data: BIOG, NAMEGEN, MIDI.BSA, VID
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0) fixture skeleton, shared by the M4 units.  Each
 * writer produces a small file the lane readers accept (tested in
 * tests/test-m4-contract.c); units extend the writers they need in their
 * own block (chargen: BIOG and NAMEGEN; music: MIDI.BSA; video: VID).
 * CLASS*.CFG and CLASSES.DAT come from lf-test-m3.h.  All text is
 * invented: no Bethesda text.
 */

#ifndef LF_TEST_M4_H
#define LF_TEST_M4_H

#include <glib.h>

G_BEGIN_DECLS

/* songs of lf_tm4_midi_bsa(): "00.HMI" .. */
#define LF_TM4_SONG_COUNT (4)

/* frames and size of lf_tm4_vid() */
#define LF_TM4_VID_FRAMES (3)
#define LF_TM4_VID_WIDTH  (4)
#define LF_TM4_VID_HEIGHT (2)

/*
 * lf_tm4_biog:
 * A BIOG questionnaire with all twelve questions, two answers each; the
 * first answer of question 1 gives "GP + 100" (gold), the second
 * "r2 +10" (reputation), the others a skill bonus.  NUL-terminated text.
 */
gchar *
lf_tm4_biog(guint class_index);

/*
 * lf_tm4_namegen:
 * A NAMEGEN.DAT whose every bank has two parts in each of its six sets
 * ("Ab".."Kl"), so every race and gender yields names.
 */
GBytes *
lf_tm4_namegen(void);

/*
 * lf_tm4_hmi:
 * One HMI song: a looped (loopStart/loopEnd) melody of @notes notes on
 * channel 0, program @program.
 */
GBytes *
lf_tm4_hmi(
	guint notes,
	guint program
);

/*
 * lf_tm4_midi_bsa:
 * MIDI.BSA with LF_TM4_SONG_COUNT songs named "00.HMI", "01.HMI", ...
 */
GBytes *
lf_tm4_midi_bsa(void);

/*
 * lf_tm4_vid:
 * A LF_TM4_VID_WIDTH x LF_TM4_VID_HEIGHT VID of LF_TM4_VID_FRAMES key
 * frames (frame n filled with colour n + 1) and a short audio start.
 */
GBytes *
lf_tm4_vid(void);

/*
 * lf_tm4_add_m4_data:
 * Writes BIOG00T0.TXT .. BIOG17T0.TXT, NAMEGEN.DAT, MIDI.BSA and the
 * intro's ANIM0000.VID into @arena2 (call lf_tm_add_m3_data() too for
 * the classes).
 */
void
lf_tm4_add_m4_data(const gchar *arena2);

/* ------------------------------------------------------------------ */
/* character creation (U4.2): TEXT.RSC, the race map, rich BIOG files  */
/* ------------------------------------------------------------------ */

/* the TEXT.RSC records lf_tm4_text_rsc() writes (invented text) */
#define LF_TM4_TEXT_QUESTIONS  (9000)   /* 40 class questions, a) b) c) */
#define LF_TM4_TEXT_RACE_BASE  (2000)   /* + 0 .. 7: race descriptions */
#define LF_TM4_TEXT_CLASS_BASE (2100)   /* + class: "Class description N" */
#define LF_TM4_TEXT_BACKSTORY  (4116)   /* + class: backstories with macros */
#define LF_TM4_TEXT_ANSWER_A   (5001)   /* "#5001": "found a coin" */
#define LF_TM4_TEXT_ANSWER_B   (5002)   /* "!5002": "kept it" */
#define LF_TM4_TEXT_CUSTOM     (5100)   /* the rich BIOG's own "#5100" backstory */

/*
 * lf_tm4_text_rsc:
 * A TEXT.RSC with the records above, 14 (bonus points), 35 (the
 * reputation note with %r1 .. %r5), 300 .. 307 (custom class and
 * reflex notes) and 2200 (gender).  Backstory 4116 + n reads
 * "%ra of %hpn." / "You %q1 and %q1a." / "Friend: %bn." with an empty
 * line between the first two lines.
 */
GBytes *
lf_tm4_text_rsc(void);

/*
 * lf_tm4_biog_rich:
 * A BIOG questionnaire that names its own backstory ("#5100") and uses
 * every effect: question 1 a: "#5001", "!5002", "GP + 100", "IT 3 0 1"
 * (a steel dagger), "RP 5"; question 1 b: "GP -1000"; question 2 a:
 * "r1 +5", "rf12 +5", "FT 3", "MR 2", "TH 4", "RD 1", "RR 2", "AE 1";
 * question 2 b: "r0 -5"; questions 3 .. 12: "22 +6" or "23 +3" (two
 * answers each).
 */
gchar *
lf_tm4_biog_rich(void);

/*
 * lf_tm4_race_map:
 * A headerless 320x200 TAMRIEL2.IMG: column band b (40 pixels wide,
 * b = 0 .. 7) is race b + 1, except the top 10 rows (0: sea).
 */
GBytes *
lf_tm4_race_map(void);

/*
 * lf_tm4_fall_exe_with_answers:
 * lf_tm_fall_exe()'s bytes with the class questionnaire's answer table
 * (the DFU table) written at @offset.
 */
GBytes *
lf_tm4_fall_exe_with_answers(gsize offset);

/*
 * lf_tm4_add_chargen_data:
 * Writes TEXT.RSC, TAMRIEL2.IMG and BIOG01T0.TXT (lf_tm4_biog_rich(),
 * replacing the plain one) into @arena2.  Call lf_tm_add_m3_data() and
 * lf_tm4_add_m4_data() first.
 */
void
lf_tm4_add_chargen_data(const gchar *arena2);

G_END_DECLS

#endif /* LF_TEST_M4_H */
