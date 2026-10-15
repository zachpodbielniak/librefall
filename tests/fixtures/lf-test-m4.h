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

/* --- MIDI.BSA block (U4.4 / U4.5, m4-music) --- */

/*
 * lf_tm4_hmi_once:
 * As lf_tm4_hmi() without the loop events: a song that plays once
 * (its notes 30 ticks apart at 120 ticks per beat).
 */
GBytes *
lf_tm4_hmi_once(
	guint notes,
	guint program
);

/*
 * lf_tm4_midi_bsa_named:
 * A MIDI.BSA of @n songs with the record names @names (e.g. the names
 * data/tables/music.yaml lists); song i has 4 + i notes; @looped picks
 * lf_tm4_hmi() or lf_tm4_hmi_once().
 */
GBytes *
lf_tm4_midi_bsa_named(
	guint               n,
	const gchar * const *names,
	gboolean            looped
);

/*
 * lf_tm4_sf2:
 * A minimal SoundFont 2 bank: one preset (bank 0, program 0) playing a
 * looped 100 Hz sine sample with root key 60, so every General MIDI
 * program and the drum channel fall back to it.  Invented data.
 */
GBytes *
lf_tm4_sf2(void);

/*
 * lf_tm4_vid:
 * A LF_TM4_VID_WIDTH x LF_TM4_VID_HEIGHT VID of LF_TM4_VID_FRAMES key
 * frames (frame n filled with colour n + 1) and a short audio start.
 */
GBytes *
lf_tm4_vid(void);

/* --- U4.8 (m4-video) block --- */

/* frames, size and frame-0 audio length of lf_tm4_vid_av() */
#define LF_TM4_AV_FRAMES (4)
#define LF_TM4_AV_SIZE   (2)

/*
 * lf_tm4_vid_av:
 * A 2x2 VID with key and delta frames and audio of distinct levels:
 * audio start 1000 x 0xC0 | key frame 0 (all colour 1) | audio 800 x
 * 0x40 | delta frame 1 (pixel 0 = 2) | delta frame 2 (pixel 1 = 3, no
 * new audio) | audio 2000 x 0xA0 and 100 x 0x60 | key frame 3 (all
 * colour 4) | audio 50 x 0x20 (tail) | end.  Frame durations in samples:
 * 1000, 800, 800, 740 (3340 in all).
 */
GBytes *
lf_tm4_vid_av(void);

/* frames and per-frame delay (ms) of lf_tm4_flc() */
#define LF_TM4_FLC_FRAMES   (3)
#define LF_TM4_FLC_DELAY_MS (50)

/*
 * lf_tm4_flc:
 * A 2x2 FLC of LF_TM4_FLC_FRAMES frames at LF_TM4_FLC_DELAY_MS: palette
 * entries 1 and 2 set, frames 1111, 2222, 1212 (FLI_COPY chunks).
 */
GBytes *
lf_tm4_flc(void);

/* --- end of the U4.8 block --- */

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
