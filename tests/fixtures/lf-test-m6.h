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

/* --- U6.5 (economy) block --- */

/* --- U6.6 (crime) block --- */

/* --- U6.7 (quests) block --- */

/*
 * lf_tm6_quest_rmb:
 * An RMB block with four buildings, each with one subrecord whose
 * exterior holds model 1000:
 *   0  tavern (15),     faction 0,   quality 5, name seed 11: interior
 *      quest spawn marker 199.11 at (100, 0, 200), item marker 199.18 at
 *      (300, 0, 400);
 *   1  guild hall (11), faction 202, quality 9, name seed 12: spawn
 *      marker at (64, 0, 64);
 *   2  house (17),      faction 0,   quality 3, name seed 13: item
 *      marker at (32, 0, 32);
 *   3  alchemist (0),   faction 0,   no markers.
 */
GBytes *
lf_tm6_quest_rmb(void);

/* a BLOCKS.BSA holding lf_tm6_quest_rmb() under each of @names */
GBytes *
lf_tm6_quest_blocks(const gchar * const *names);

/*
 * lf_tm6_write_quest_pack:
 * Writes an invented Daggerfall Unity quest pack into @dir (Tables/
 * with the Quests-*.txt tables, Quests/ with the quests below), for
 * quests.source "dfu" and quests.dfu-path @dir:
 *
 *   TQTOWN     a town quest: a local tavern, a local house, an
 *              innkeeper placed at the tavern, a letter placed at the
 *              house, two rats; toting the letter and clicking the
 *              innkeeper ends it with 10 gold and repute +7
 *   TQFAR      a fixed place (Sentinel Docks by location id 1234), a
 *              remote dungeon, a remote keep exterior, the individual
 *              Lord Fixture (206) placed in the dungeon, a reveal, and a
 *              teleport task (variable _go_)
 *   TQKEEP     a fixed dungeon (Castle Test, by location id 4322 - 1)
 *   M0C00Y90   a Fighters Guild joining quest (a questor, a remote
 *              dungeon, rats); the offer, accept and refuse messages
 *   M0B00Y91 M0B20Y92  members' quests, rank 0 and rank 2
 *   E0B00Y93 C0B00Y94  temple members' quests: Arkay's, any temple's
 *   K0C01Y95   a merchants' one-time quest   K0C30Y96 merchants, level 3
 *   R0C00Y97   a nobility quest
 *   Z0C00Y98 M0A00Y99  a Daedra and a prospect quest (never listed)
 */
void
lf_tm6_write_quest_pack(const gchar *dir);

/* the number of quests lf_tm6_write_quest_pack() lists for offers */
#define LF_TM6_LISTED_QUESTS (8)

G_END_DECLS

#endif /* LF_TEST_M6_H */
