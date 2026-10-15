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

G_END_DECLS

#endif /* LF_TEST_M4_H */
