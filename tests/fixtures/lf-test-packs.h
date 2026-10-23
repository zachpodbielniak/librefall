/*
 * lf-test-packs.h - synthetic asset packs: animal frames and an enemy pack
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Writes the two Daggerfall Unity pack layouts the pack-sprites unit
 * reads, as .dfmod bundles (lf-test-dfmod.h) or loose directories:
 * animal frames (Textures/201_<record>-<frame>.png) and an enemy pack in
 * the shape of Daggerfall Enemy Expansion (Text/<name>.csv definitions and
 * custom sprite archives).  Only our own synthetic content: solid
 * colour images and made-up enemies; no Daggerfall or pack data.
 */

#ifndef LF_TEST_PACKS_H
#define LF_TEST_PACKS_H

#include <glib.h>

G_BEGIN_DECLS

/* the synthetic enemy pack (lf_test_packs_enemy_*):
 *   monster 256 "Test Goblin"  archive 1600, 21 records: 0-4 move (4
 *     frames), 5-9 attack (3), 10-14 hurt (1), 15-19 idle (2), 20 the
 *     corpse (1); record r is (8 + r) x 16 pixels; a sidecar in its own
 *     folder (Textures/test - goblin/1600_0-0.xml) scales record 0 by 0.5
 *   monster 257 "Test Wisp"    archive 1602: no sprites anywhere
 *   class 384 "Test Druid"     archive 1509 (records 0-19 as 1600, 20-24
 *     the spell, 4 frames, 25 the corpse), casts magic, forced female
 *   class 387 "Test Rider"     archive 1600, team Criminals (the farm
 *     raids' newcomer, data/tables/enemy-expansion.yaml)
 *   monster 258 "Test Shade"   archive 1600, Group Undead, Affinity Skeletal,
 *     NoBlood, OnHit 3 (the spiders' paralysis); no Language
 *   monster 259 "Test Hexer"   casts (NoSpellAnims): Spellbook "500,
 *     FireDaedra, Bogus" (Bogus is unknown), OnHit 10 (spell 500), Group
 *     "Elementals" and Language "Klingon" (both unknown)
 *   monster 260 "Test Regrower" corpse 1600-19, whose prefab
 *     (1600_19.imported.json) gets it back up after 2 s, ash 1600-18;
 *     OnHit 77 (unknown)
 *   monster 256 also has OnHit 1 (the rat's disease, 5 %) and a row
 *     "oops" without an id follows (skipped)
 *   class 388 "Test Sentry"    EquipmentTable Guard (the city watch's
 *     equipment rules), Language Etiquette
 *   SpellRecords.json: 66 "Test Spider Touch" (Paralyze 0/-1), 500 "!Test Leech" (Transfer Health 11/8), 501 "!Test
 *     Odd" (an unknown 99/3 and Damage Health 4/0), 502 (only an unknown
 *     effect: not castable), an entry that is no object, one without index
 *   modsettings.json: DisableTrollRespawn false
 *   career "Goblin" (Strength 77, Fire Immune) and "Druid"
 *   ClassicMonsterReplacement: id 0 MaxHealth 99, Team Nymphs
 *   DefaultTableReplacement: table 0 = 256 everywhere but slot 3 (257,
 *     which is left out: the classic entry stays) and slot 4 (384);
 *     "TestCave" (6, all 258), "TestTwin" ({19; 6}, all 259), "TestDune"
 *     ({21; 20}, all 260), "TestMoved" (7, all 256, then moved to 8: all 384),
 *     "TestShort" (8, too few columns: skipped).  Index 6 so has three
 *     candidates (TestCave, TestTwin, the classic DefaultNaturalCave),
 *     19, 20, 21 and 8 two (the pack's, then the classic one), 7 none
 *   monster 258 also has NoShadow; monster 260 has attack sequences 2
 *     and 3 without their chances (the defaults 50 and 25) */
#define LF_TEST_PACKS_MONSTER        (256)
#define LF_TEST_PACKS_MISSING        (257)
#define LF_TEST_PACKS_CLASS          (384)
#define LF_TEST_PACKS_RIDER          (387)
#define LF_TEST_PACKS_SHADE          (258)
#define LF_TEST_PACKS_HEXER          (259)
#define LF_TEST_PACKS_REGROWER       (260)
#define LF_TEST_PACKS_SENTRY         (388)
#define LF_TEST_PACKS_MONSTER_TEX    (1600)
#define LF_TEST_PACKS_MISSING_TEX    (1602)
#define LF_TEST_PACKS_CLASS_TEX      (1509)

/* the bundle of the enemy pack */
GBytes *lf_test_packs_enemy_bundle(void);

/* the enemy pack loose under @dir (Text/, Textures/), as lf-dump writes it */
void lf_test_packs_enemy_write_loose(const gchar *dir);

/* Textures/1600_0-0_Emission.png under @dir: the 8 x 16 frame's map,
 * rows 0-3 transparent, rows 4-7 opaque black (no glow), rows 8-15
 * opaque (200, 100, 50) (glows) */
void lf_test_packs_enemy_write_emission(const gchar *dir);

/* modsettings.json under @dir with DisableTrollRespawn = @respawn_off */
void lf_test_packs_enemy_write_settings(const gchar *dir, gboolean respawn_off);

/* @text at @dir/@relative (directories made) */
void lf_test_packs_enemy_write_text(const gchar *dir, const gchar *relative, const gchar *text);

/* a bundle of animal frames: Textures/201_<record>-0 .. -(frames - 1),
 * each 2 x 2 RGBA of colour @shade */
GBytes *lf_test_packs_animal_bundle(guint record, guint frames, guint8 shade);

/* a solid @width x @height PNG at @dir/@relative (directories made) */
void lf_test_packs_write_png(const gchar *dir, const gchar *relative, guint width, guint height);

/* <assets>/<id>/librefall-asset.yaml: the pack counts as installed */
void lf_test_packs_install_manifest(const gchar *assets, const gchar *id);

G_END_DECLS

#endif /* LF_TEST_PACKS_H */
