/*
 * lf-test-m6.h - synthetic M6 game data: FACTION.TXT
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) fixture skeleton, shared by the M6 units.  Every
 * writer produces a small file the readers accept (tested in
 * tests/test-m6-contract.c); units extend the writers they need in their
 * own block below.  All names are invented: no Bethesda text.
 */

#ifndef LF_TEST_M6_H
#define LF_TEST_M6_H

#include <librefall.h>

G_BEGIN_DECLS

/* the factions of lf_tm6_faction_txt() (ids) */
#define LF_TM6_FACTION_REALM      (201)  /* province of region 0 (file region 1, 1-based) */
#define LF_TM6_FACTION_SWORDS     (202)  /* group, fighters guild (ggroup 11), rep 0 */
#define LF_TM6_FACTION_SPARKS     (203)  /* group, mages guild (ggroup 10), rep 0 */
#define LF_TM6_FACTION_TEMPLE     (204)  /* temple, holy order (ggroup 17), rep 5 */
#define LF_TM6_FACTION_MERCHANTS  (205)  /* generic group, merchants (sgroup 1) */
#define LF_TM6_FACTION_LORD       (206)  /* individual of the realm, nobility (sgroup 3) */
#define LF_TM6_FACTION_THIEVES    (207)  /* thieves, underworld (sgroup 4), enemy of 202 */
#define LF_TM6_FACTION_COUNT      (7)

/*
 * lf_tm6_faction_txt:
 * An invented FACTION.TXT in the classic layout (CRLF lines, tab
 * nesting): the realm 201 with the guilds, temple, merchants, lord and
 * thieves 202 .. 207 below it.
 */
GBytes *
lf_tm6_faction_txt(void);

/*
 * lf_tm6_add_m6_data:
 * Writes FACTION.TXT into @arena2 (call lf_tm_add_m3_data() for
 * classes and items, lf_ts_world_setup() for the world).
 */
void
lf_tm6_add_m6_data(const gchar *arena2);

/* --- U6.2 (society) block --- */

/* --- U6.3 (npcs) block --- */

/* --- U6.4 (talk) block --- */

/* records of lf_tm6_talk_text_rsc() worth naming (all text invented) */
#define LF_TM6_TEXT_JOKE        (200)   /* "Joke one." | "Joke two." */
#define LF_TM6_TEXT_MACROS      (9100)  /* "Hi %pcn of %cn, %tim on %dat. %zzz 50%" */
#define LF_TM6_TEXT_VARIANTS    (9101)  /* "First %pcf" | "Second %pcf" | "Third" */
#define LF_TM6_TEXT_LINES       (9102)  /* "Line one %pcn" / "Line two" (two lines) */

/*
 * lf_tm6_talk_text_rsc:
 * A TEXT.RSC with invented texts under every record id the talk system
 * reads (greetings 7206 .. 7209 and 8550 .. 8571, the player's
 * questions 7212 .. 7233, the answers 7250 .. 7304, directions 7332 /
 * 7333, work 7211 and 8075 .. 8078, news 1400 / 1401 / 1457, regional
 * 10 / 11, organizations 860 .. 895, joke 200, oaths 201 .. 208) plus
 * the macro records above.  Each answer names its record ("Answer 7256:
 * ...") so tests can tell which one was chosen.
 */
GBytes *
lf_tm6_talk_text_rsc(void);

/*
 * lf_tm6_add_talk_data:
 * Writes lf_tm6_talk_text_rsc() as TEXT.RSC into @arena2 (replacing
 * any other) and FACTION.TXT (lf_tm6_add_m6_data()).
 */
void
lf_tm6_add_talk_data(const gchar *arena2);

/* --- U6.5 (economy) block --- */

/* --- U6.6 (crime) block --- */

/* --- U6.7 (quests) block --- */

G_END_DECLS

#endif /* LF_TEST_M6_H */
