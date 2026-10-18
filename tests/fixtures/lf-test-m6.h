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
#define LF_TM6S_FACTION_COUNT  (23)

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
 * lf_tm6_set_people_store:
 * U13.6: the next lf_tm6_people_rmb() gives building 1 @building_type
 * instead of the general store and, when @extra_model is not 0, a third
 * interior model @extra_model at (800, 0, 500) (a bed: 41000).  Call
 * before lf_tm6_add_people_data(); lf_tm6_set_people_store(9, 0)
 * restores the default.
 */
void
lf_tm6_set_people_store(
	guint8  building_type,
	guint32 extra_model
);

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

/*
 * lf_tm6_add_building:
 * Makes a building of the current town known to the session's economy
 * (lf_economy_add_building()): @type at block (@block_x, @block_y),
 * record @record, quality @quality, owned by @faction, named @name.
 * Returns its packed key.
 */
gint
lf_tm6_add_building(
	LfSession      *session,
	LfBuildingType  type,
	guint           block_x,
	guint           block_y,
	guint           record,
	gint            quality,
	gint            faction,
	const gchar    *name
);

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
