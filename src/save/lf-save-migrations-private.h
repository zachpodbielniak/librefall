/*
 * lf-save-migrations-private.h - every built-in save section's version
 *                                and the conversion steps between them
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U8.1 (save conversion).  Not installed and not introspected: it hands
 * out libregnum's LrgSaveMigrator.
 *
 * THE ONE PLACE for save versions.  A change that alters a saved layout
 *
 *   1. raises that section's LF_SAVE_VERSION_* below (or
 *      LF_SAVE_FORMAT_VERSION in lf-save-game.h for a file-level change),
 *   2. adds the step from the old version in lf-save-migrations.c
 *      (section_steps[] or document_steps[]),
 *   3. adds a text fixture of the old layout under tests/fixtures/saves/
 *      and its checks in tests/test-save-migration.c,
 *
 * all in the same commit (docs/save/conversion.org).  A section that is
 * registered with lf_save_game_register_section() by a built-in
 * subsystem passes its LF_SAVE_VERSION_* there and is listed in
 * builtin_versions[] (lf-save-migrations.c), so --upgrade-saves converts
 * it without a running session.
 */

#ifndef LF_SAVE_MIGRATIONS_PRIVATE_H
#define LF_SAVE_MIGRATIONS_PRIVATE_H

#include "librefall.h"

#include <libregnum.h>

G_BEGIN_DECLS

/* --- the file's own sections (lf-save-game.c) --- */
#define LF_SAVE_VERSION_HEADER         (1)
#define LF_SAVE_VERSION_SESSION        (1)
#define LF_SAVE_VERSION_TIME           (1)
#define LF_SAVE_VERSION_WORLD          (2)   /* M13: an optional "custom-dungeon" (U13.4) */
#define LF_SAVE_VERSION_PLAYER         (4)   /* M11: item states at layout 2; 3: skills past 100, gains (U11.4); 4: item states at layout 3 (M21) */
#define LF_SAVE_VERSION_ENTITIES       (6)   /* M11: item states at layout 2; 3: each foe's "foe" (U11.2); 4: item states at layout 3 (M21); 5: champions' power clocks (G9); 6: the streamed pixels' enemies, "wild" (pack gaps) */
#define LF_SAVE_VERSION_LOOT           (4)   /* M11: item states at layout 2; 3: item states at layout 3 (M21); 4: the streamed pixels' piles, "wild" (pack gaps) */
#define LF_SAVE_VERSION_ACTIONS        (1)
#define LF_SAVE_VERSION_HOOKS          (1)

/* --- sections built-in subsystems register --- */
#define LF_SAVE_VERSION_PROGRESSION    (1)   /* session/lf-session.c (M4) */
#define LF_SAVE_VERSION_TRAVEL         (1)   /* session/lf-session.c (M6 lanes) */
#define LF_SAVE_VERSION_WEATHER        (1)
#define LF_SAVE_VERSION_AUTOMAP        (1)
#define LF_SAVE_VERSION_QUESTS         (1)
#define LF_SAVE_VERSION_FACTIONS       (1)
#define LF_SAVE_VERSION_GUILDS         (1)
#define LF_SAVE_VERSION_BUILDINGS      (1)
#define LF_SAVE_VERSION_NPCS           (1)
#define LF_SAVE_VERSION_TALK           (1)
#define LF_SAVE_VERSION_ECONOMY        (3)   /* M11: item states at layout 2; 3: item states at layout 3 (M21) */
#define LF_SAVE_VERSION_CRIME          (1)
#define LF_SAVE_VERSION_CURSES         (1)
#define LF_SAVE_VERSION_DAEDRA         (1)
#define LF_SAVE_VERSION_MAINQUEST      (1)
#define LF_SAVE_VERSION_MOVEMENT       (2)   /* physics/lf-movement.c (2: M10 parkour) */
#define LF_SAVE_VERSION_HISTORY        (1)   /* entity/lf-player-history.c */
#define LF_SAVE_VERSION_CLASSIC_IMPORT (1)   /* save/classic/lf-classic-import.c */
#define LF_SAVE_VERSION_UI_ADDONS      (1)   /* ui/addons/lf-ui-addon-host.c */
#define LF_SAVE_VERSION_ESCORT_FACES   (1)   /* quest/lf-escort-faces.c */
#define LF_SAVE_VERSION_QUEST_WORLD    (1)   /* quest/lf-quest-session-world.c */
#define LF_SAVE_VERSION_TRANSPORT      (3)   /* transport/lf-transport.c; M11: item states at layout 2; 3: item states at layout 3 (M21) */
#define LF_SAVE_VERSION_GUIDANCE       (1)   /* quest/lf-quest-guidance.c (U8.2) */
#define LF_SAVE_VERSION_ACTION_BARS    (1)   /* actionbar/lf-action-bars.c (U8.3) */
#define LF_SAVE_VERSION_EQUIPMENT_SETS (1)   /* actionbar/lf-action-bars.c (U8.3) */
#define LF_SAVE_VERSION_MACROS         (1)   /* macro/lf-macro-runner.c (U8.3) */
#define LF_SAVE_VERSION_ACHIEVEMENTS   (1)   /* achievement/lf-achievements.c (U8.5) */
#define LF_SAVE_VERSION_SKILL_GAINS    (1)   /* character/lf-skill-tracker.c (U8.5) */
#define LF_SAVE_VERSION_MAP_PINS       (1)   /* explore/lf-map-pins.c (U8.8) */
#define LF_SAVE_VERSION_JOURNEY        (1)   /* travel/lf-journey.c (U10.2) */
#define LF_SAVE_VERSION_STEEDS         (5)   /* steeds/lf-steeds.c (U10.3); M11: item states at layout 2; 3: item states at layout 3 (M21); 4: a horse's health (G2); 5: the steed's rarity (G10) */
#define LF_SAVE_VERSION_GEAR           (1)   /* gear/lf-gear.c (U11.1) */
#define LF_SAVE_VERSION_MASTERY        (1)   /* mastery/lf-mastery.c (U11.4) */
#define LF_SAVE_VERSION_COMBAT         (1)   /* feel/lf-combat-feel.c (U11.5) */
#define LF_SAVE_VERSION_REVENANTS      (2)   /* foes/lf-revenants.c (U12.3); 2: each record's learned "habit" and "weakness-known" (G9) */
#define LF_SAVE_VERSION_DELVES         (2)   /* delves/lf-delves.c (U12.5); 2: a run saved inside resumes ("resume" and its fields, G9) */
#define LF_SAVE_VERSION_PROFESSIONS    (1)   /* professions/lf-professions.c (U13.1) */
#define LF_SAVE_VERSION_WORLD_QUESTS   (2)   /* worldquests/lf-world-quests.c (U13.2; 2: pending rare mounts, U13.11) */
#define LF_SAVE_VERSION_TRANSMOG       (1)   /* transmog/lf-transmog.c (U21.2) */
#define LF_SAVE_VERSION_HUNTS          (1)   /* hunts/lf-hunts.c (U13.3) */
#define LF_SAVE_VERSION_GATES          (1)   /* events/lf-gates.c (U13.4) */
#define LF_SAVE_VERSION_WORLD_BOSSES   (2)   /* events/lf-world-bosses.c (U13.4); 2: lockouts, mounts (U19.3) */
#define LF_SAVE_VERSION_ESTATE         (1)   /* estate/lf-estate.c (U13.5) */
#define LF_SAVE_VERSION_BUSINESSES     (1)   /* estate/lf-business.c (U13.5) */
#define LF_SAVE_VERSION_INVESTMENTS    (1)   /* estate/lf-investments.c (U13.5) */
#define LF_SAVE_VERSION_LIVING         (2)   /* living/lf-living.c (U13.6; 2: the damage of plundered towns, U13.11) */
#define LF_SAVE_VERSION_SURVIVAL       (1)   /* survival/lf-survival.c (U13.7) */
#define LF_SAVE_VERSION_LAW            (2)   /* crime/lf-law.c (U13.8); 2: the fences' stock (gaps G10) */
#define LF_SAVE_VERSION_ACTIVITIES     (4)   /* activities/lf-activities.c (U13.9); 2: the world items' states at layout 3 (M21); 3: exterior items in the pixel's fixed frame (gaps G1); 4: the games in play (gaps G10) */
#define LF_SAVE_VERSION_ATMOSPHERE     (1)   /* world/lf-atmosphere.c (U14.2) */
#define LF_SAVE_VERSION_SEA            (1)   /* sea/lf-sea.c (U15.1) */
#define LF_SAVE_VERSION_NAVAL          (2)   /* sea/lf-naval.c (U15.2; 2: the gaps unit) */
#define LF_SAVE_VERSION_CAPTAIN        (1)   /* captain/lf-captain.c (U15.3) */
#define LF_SAVE_VERSION_BOTS           (1)   /* bots/lf-bots.c (U17.2) */
#define LF_SAVE_VERSION_BIG_CONTENT    (1)   /* bigcontent/lf-big-content.c (U19.4) */
#define LF_SAVE_VERSION_SPIRIT         (1)   /* spirit/lf-spirit.c (U21.6) */
#define LF_SAVE_VERSION_BANK_VAULT     (1)   /* economy/lf-bank-vault.c (the gaps unit, G4) */
#define LF_SAVE_VERSION_WORLD_VARIANTS (1)   /* session/lf-session.c (G7): the world-data variants chosen */
#define LF_SAVE_VERSION_FARMS          (1)   /* living/lf-farm-raids.c (M23 U23.3): farms a raid destroyed */
#define LF_SAVE_VERSION_AIRSHIP        (1)   /* travel/lf-airship.c (M23 U23.4): the owned airship, its hold, where it is */
#define LF_SAVE_VERSION_CHALK          (1)   /* items/lf-chalk.c (M23 U23.4): chalk marks per interior */
#define LF_SAVE_VERSION_HARVEST        (1)   /* items/lf-harvest.c (pack-behaviours): harvested crop flats */

/*
 * lf_save_migrations_builtin_version:
 * The current version of a built-in section (the file's own and those
 * built-in subsystems register), 0 for any other name.
 */
G_GNUC_INTERNAL guint
lf_save_migrations_builtin_version(const gchar *section);

/*
 * lf_save_migrations_new_migrator:
 * A migrator at LF_SAVE_FORMAT_VERSION that knows every built-in
 * section's version and holds every built-in step.  The save game adds
 * mod sections and their steps to its own one.
 */
G_GNUC_INTERNAL LrgSaveMigrator *
lf_save_migrations_new_migrator(void);

G_END_DECLS

#endif /* LF_SAVE_MIGRATIONS_PRIVATE_H */
