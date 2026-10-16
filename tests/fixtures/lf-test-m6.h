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

/*
 * The people block lf_tm6_people_rmb() writes (every exterior block of
 * the session fixture after lf_tm6_add_people_data()):
 *
 *   ground   every tile a road (record 46) except the northern tile row,
 *            water (record 0); scenery none
 *   automap  empty except a building square, pixels x and y 16 .. 31
 *   building 0 (house1, type 17) at (1024, 2048): exterior model 1000 and
 *            one exterior person 182.1 of the lord (206) at (64, 0, 64)
 *   building 1 (general store, type 9, faction 205, quality 12, name seed
 *            77) at (2048, 1024): exterior model 1000; interior models
 *            1000 and door face 2000, an enter marker 199.8 at
 *            (64, -32, 128) and two people: 182.2 of the merchants (205)
 *            at (400, 0, 300) and 182.3 without faction, female (flags
 *            32), at (600, 0, 300)
 *   block    a light 210.1 at (100, 0, 200) and a person 182.0 of the
 *            merchants (205) at (2000, 0, -1000)
 */
#define LF_TM6_PEOPLE_STORE          (1)     /* building record with people */
#define LF_TM6_PEOPLE_STORE_TYPE     (9)
#define LF_TM6_PEOPLE_BLOCKED_MIN    (16)    /* automap square, pixels */
#define LF_TM6_PEOPLE_BLOCKED_MAX    (31)

/* the RMB block described above */
GBytes *
lf_tm6_people_rmb(void);

/*
 * lf_tm6_people_rdb:
 * lf_tb_rdb(1000, 0) plus a person: TEXTURE.182 record 1 of the lord
 * (206), female (flags 32), at (512, -32, 256) (object 3 of the root).
 */
GBytes *
lf_tm6_people_rdb(void);

/* an invented FLATS.CFG: 182.1 female with portrait 7, 182.2 male with 9 */
GBytes *
lf_tm6_flats_cfg(void);

/*
 * lf_tm6_add_people_data:
 * On a session fixture ARENA2 (lf_ts_world_setup()): FACTION.TXT,
 * NAMEGEN.DAT (lf_tm4_namegen()), FLATS.CFG, the interior models and
 * people archive (lf_td_add_interior_data()), and BLOCKS.BSA rewritten
 * with lf_tm6_people_rmb() for every exterior block and
 * lf_tm6_people_rdb() for every dungeon block.
 */
void
lf_tm6_add_people_data(const gchar *arena2);

/* --- U6.4 (talk) block --- */

/* --- U6.5 (economy) block --- */

/* --- U6.6 (crime) block --- */

/* --- U6.7 (quests) block --- */

G_END_DECLS

#endif /* LF_TEST_M6_H */
