/*
 * lf-test-m7.h - shared fixtures of the M7 contract and units
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 contract (U7.0).  Synthetic data for the main quest, the endings,
 * the cinematics and the certification harness.  Everything is invented:
 * quest names in the story range (S0000990 ..) that the user's data
 * never uses, global variable names of our own, numbers only where the
 * engine needs numbers.  Units extend this file in their own blocks
 * (U7.1 story quests with Totem / Mantella items and special sites, U7.2
 * quests the certification helpers drive).
 */

#ifndef LF_TEST_M7_H
#define LF_TEST_M7_H

#include <librefall.h>

G_BEGIN_DECLS

/* the invented story quests of lf_tm7_write_story_pack() */
#define LF_TM7_STORY_QUEST   "S0000990"
#define LF_TM7_ENDING_QUEST  "S0000991"

/* the video numbers they play */
#define LF_TM7_STORY_VIDEO   (5)
#define LF_TM7_ENDING_VIDEO  (10)

/*
 * lf_tm7_write_story_pack:
 * Writes a Daggerfall Unity style quest pack into @dir (Tables/ and
 * Quests/, for quests.source "dfu" and quests.dfu-path @dir): the M6
 * pack (lf_tm6_write_quest_pack()) plus
 *
 *   S0000990  a story quest: its start-up plays video 5 and sets the
 *             global variable 31 (an invented name)
 *   S0000991  an ending quest: when the global variable 18 (the Blades
 *             ending of LfEnding) is set, it plays video 10 and ends
 *
 * Quests-GlobalVars.txt names 0, 11 .. 18 and 31 with invented names.
 */
void
lf_tm7_write_story_pack(const gchar *dir);

/* --- U7.1 (m7-mainquest) --- */

/* --- U7.2 (m7-certify) --- */

/* the invented quest lf_tm7_write_certify_pack() adds */
#define LF_TM7_CERT_QUEST  "TQCERT"
/* the message its last task shows */
#define LF_TM7_CERT_DONE   (1011)

/*
 * lf_tm7_write_certify_pack:
 * The story pack (lf_tm7_write_story_pack()) plus TQCERT, a quest the
 * certification actions play through:
 *
 *   gem       a letter placed in ruin
 *   gate      an innkeeper (local) placed at inn
 *   stranger  an innkeeper (local) never placed
 *   inn       a local tavern
 *   ruin      a remote ruined castle (the session fixture's dungeon)
 *   ghoul     one rat placed in ruin
 *   there     set while the player is at ruin
 *   slain     killed 1 ghoul
 *   met       clicked npc gate
 *   done      toting gem and gate clicked saying 1011; end quest
 */
void
lf_tm7_write_certify_pack(const gchar *dir);

G_END_DECLS

#endif /* LF_TEST_M7_H */
