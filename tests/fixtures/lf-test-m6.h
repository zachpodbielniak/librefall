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

/* the factions of lf_tm6_society_faction_txt() (ids as the real data) */
#define LF_TM6S_REALM          (201)  /* province, region 0 */
#define LF_TM6S_FIGHTERS       (41)   /* fighters guild, ally 40, enemy 42 */
#define LF_TM6S_FIGHTER_TRAIN  (849)  /* its trainers (gg 23, as classic) */
#define LF_TM6S_FIGHTER_QUEST  (851)  /* its questers */
#define LF_TM6S_MAGES          (40)   /* mages guild */
#define LF_TM6S_MAGE_QUEST     (63)   /* its questers */
#define LF_TM6S_MAGE_TELEPORT  (62)   /* its teleporters */
#define LF_TM6S_THIEVES        (42)   /* thieves guild (gg 4) */
#define LF_TM6S_BROTHERHOOD    (108)  /* dark brotherhood */
#define LF_TM6S_DEITY          (21)   /* a god (Arkay's id) */
#define LF_TM6S_TEMPLE         (82)   /* its temple, holy order */
#define LF_TM6S_TEMPLE_TRAIN   (241)  /* its trainers */
#define LF_TM6S_GENERIC_TEMPLE (450)  /* the generic temple */
#define LF_TM6S_TEMPLE_HEALERS (813)  /* temple healers (cure disease) */
#define LF_TM6S_ORDER          (368)  /* a knightly order of region 0 */
#define LF_TM6S_GENERIC_ORDER  (844)  /* the generic knightly order */
#define LF_TM6S_ORDER_SMITH    (845)  /* its smiths (armor) */
#define LF_TM6S_COVEN          (419)  /* a witches coven (the Glenmoril id) */
#define LF_TM6S_COVEN2         (420)  /* another coven */
#define LF_TM6S_SHOPS          (510)  /* merchants marked as fighters */
#define LF_TM6S_HIRCINE        (4)    /* a daedra prince */
#define LF_TM6S_SHEOGORATH     (9)    /* another */
#define LF_TM6S_FACTION_COUNT  (22)

/*
 * lf_tm6_society_faction_txt:
 * An invented FACTION.TXT for the guild rules: the realm, the guilds
 * with service NPC factions under them, a god with a temple, the
 * generic temple and order, an order, two covens, the shops faction and
 * two princes.  Names are invented.
 */
GBytes *
lf_tm6_society_faction_txt(void);

/* the TEXT.RSC records of lf_tm6_society_text_rsc() (invented text) */
#define LF_TM6S_TEXT_ELIGIBLE  (681)  /* "Invented: %fon will take you." */
#define LF_TM6S_TEXT_WELCOME   (684)
#define LF_TM6S_TEXT_PROMOTION (686)  /* "Invented: you are now %lev." */

/*
 * lf_tm6_society_text_rsc:
 * A TEXT.RSC with invented guild messages: 681, 684, 686 (fighters),
 * 667 / 668 (demotion, expulsion), 3100 (two alternatives), 8
 * (training, "%a"), 30, 260 .. 262 (curing, "%a"), 350, 402, 480 ..
 * 484, 702, 703, 5221, 4022, 4023, 460 .. 463.
 */
GBytes *
lf_tm6_society_text_rsc(void);

/*
 * lf_tm6_society_name_pool:
 * A run of invented NUL-terminated strings laid out as the 1.07.213
 * release's name pool (data/tables/buildings.yaml): the fingerprint,
 * then ordinal n reads "W<n>" ("Wm<n>" below 0) padded with 'x' to the
 * length the variant checks want.  Ordinal 62 ("W62") is the fighters'
 * rank 0 title.
 */
GBytes *
lf_tm6_society_name_pool(void);

/* the title lf_tm6_society_name_pool() gives ordinal @ordinal (newly allocated) */
gchar *
lf_tm6_society_pool_word(gint ordinal);

/*
 * lf_tm6_add_society_data:
 * Writes the society FACTION.TXT, TEXT.RSC and NAMEGEN.DAT into
 * @arena2 and FALL.EXE (lf_tm_fall_exe() with the name pool appended)
 * into its parent.  Call after lf_tm_add_m3_data().
 */
void
lf_tm6_add_society_data(const gchar *arena2);

/*
 * The town of lf_tm6_society_maps() / _blocks(): "Fixton", region 0,
 * 3 x 1 blocks (the Sentinel Docks block names) with these buildings
 * (block x, record):
 *   0:0 tavern (MAPS: seed 500, quality 12)   0:1 house1
 *   0:2 general store (seed 777, faction 205, quality 8)
 *   0:3 house2 of faction 42 (the thieves' house)
 *   1:0 temple (faction 21)   1:1 guild hall (faction 41, quality 15)
 *   1:2 bank (seed 3)         1:3 palace (quality 20)
 *   2:0 guild hall, other name KRAVE01.HS2 (becomes faction 414)
 *   2:1 house for sale        2:2 alchemist (no MAPS entry left)
 *   2:3 town23 (the city wall)
 * Building i sits at (1000 + 500 i, 2000) in its block.
 */
#define LF_TM6S_TOWN_NAME "Fixton"

GBytes *
lf_tm6_society_maps(void);

GBytes *
lf_tm6_society_blocks(void);

/* --- U6.3 (npcs) block --- */

/* --- U6.4 (talk) block --- */

/* --- U6.5 (economy) block --- */

/* --- U6.6 (crime) block --- */

/* --- U6.7 (quests) block --- */

G_END_DECLS

#endif /* LF_TEST_M6_H */
