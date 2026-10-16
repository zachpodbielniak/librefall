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

G_END_DECLS

#endif /* LF_TEST_M6_H */
