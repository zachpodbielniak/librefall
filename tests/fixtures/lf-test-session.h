/*
 * lf-test-session.h - a synthetic world ready for an LfSession
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The session fixture is lf_tl_make_overworld()'s ARENA2 (MAPS.BSA with
 * CLIMATE/POLITIC.PAK, BLOCKS.BSA with every referenced block, a real
 * WOODS.WLD and the textures and model the builders need; plus the
 * winter ground and nature archives TEXTURE.303 / TEXTURE.505, since a
 * new game starts in Morning Star) plus the
 * configuration, hook bus and VFS a session is created from.  The
 * locations that matter for a new game:
 *
 *   (100, 200)  "Sentinel Docks", region 0: a town without a dungeon;
 *   (101, 200)  "Castle Test", region 0: a town with a 14-block
 *               dungeon (the Privateer's Hold stand-in);
 *   (5, 5)      "castle TEST", region 2: no dungeon;
 *   anything else: no location.
 */

#ifndef LF_TEST_SESSION_H
#define LF_TEST_SESSION_H

#include <librefall.h>

G_BEGIN_DECLS

/* the start cells of the fixture's locations */
#define LF_TS_DUNGEON_X    (101)
#define LF_TS_DUNGEON_Y    (200)
#define LF_TS_DUNGEON_NAME "Castle Test"
#define LF_TS_TOWN_X       (100)
#define LF_TS_TOWN_Y       (200)
#define LF_TS_TOWN_NAME    "Sentinel Docks"
#define LF_TS_EMPTY_X      (50)
#define LF_TS_EMPTY_Y      (50)

/*
 * LfTsWorld:
 * A temporary ARENA2 with the objects a session needs.  The config
 * starts at the dungeon cell with a 3 x 3 exterior view (fast) and
 * otherwise the built-in defaults.
 */
typedef struct {
	gchar     *root;     /* temporary directory, removed on teardown */
	gchar     *arena2;
	LfConfig  *config;
	LfHookBus *hooks;
	LfVfs     *vfs;
} LfTsWorld;

/* creates the world; assert on failure */
void
lf_ts_world_setup(LfTsWorld *world);

/* releases everything and deletes the directory */
void
lf_ts_world_teardown(LfTsWorld *world);

/* lf_session_new() on the world's objects; asserts success */
LfSession *
lf_ts_world_new_session(LfTsWorld *world);

/*
 * lf_ts_run_librefall:
 * Runs build/<type>/librefall (found next to the running test's
 * tests/ directory) with LIBREFALL_ARENA2 = @arena2, autodetection
 * off, --no-c-config --no-yaml-config --no-mods and @args appended.
 * Returns the exit status, -1 when the child did not exit normally.
 */
gint
lf_ts_run_librefall(
	const gchar          *arena2,
	const gchar * const  *args,
	gchar               **out_stdout,
	gchar               **out_stderr
);

G_END_DECLS

#endif /* LF_TEST_SESSION_H */
