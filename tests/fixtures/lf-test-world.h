/*
 * lf-test-world.h - a complete synthetic ARENA2 directory
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The world is the MAPS.BSA fixture of lf-test-maps.h on top of the
 * lf_td_make_arena2() tree, plus every block its locations reference,
 * so the real reader -> builder path (and the librefall binary) can
 * load it end to end.
 */

#ifndef LF_TEST_WORLD_H
#define LF_TEST_WORLD_H

#include <glib.h>

G_BEGIN_DECLS

/* where lf_tb_rmb() places the building (model 1000) in every RMB */
#define LF_TL_BUILDING_X (1024)
#define LF_TL_BUILDING_Z (2048)

/*
 * lf_tl_make_world:
 * @root: an existing directory
 * @omit: (nullable): NULL-terminated block names to leave out of
 *   BLOCKS.BSA (for missing-block tests)
 *
 * Creates <root>/ARENA2 with lf_td_make_arena2()'s files and:
 *   - MAPS.BSA from lf_tm_build_maps(LF_TM_CORRUPT_NONE);
 *   - CLIMATE.PAK, woodlands (temperate, nature 504, ground 302)
 *     everywhere, so every location builds with the archives present;
 *   - POLITIC.PAK, base 64 plus lf_tm_politic_points;
 *   - BLOCKS.BSA with, for every exterior block name of every
 *     location, lf_tb_rmb(1000, LF_TL_BUILDING_X, LF_TL_BUILDING_Z, 0),
 *     and for every dungeon block, lf_tb_rdb(1000, 0);
 *   - empty DAGGER.SND, WOODS.WLD and TEXTURE.000 - TEXTURE.471 (only
 *     where no real archive was written), so LfInstall validation
 *     accepts the directory.
 *
 * Block names are asked from the readers (lf_location_get_block_names,
 * lf_location_get_dungeon_blocks), never hard-coded.
 * Returns: the ARENA2 path; free with g_free()
 */
gchar *
lf_tl_make_world(
	const gchar         *root,
	const gchar * const *omit
);

/* WOODS.WLD written by lf_tl_make_overworld(): small heights ramp east
 * from column LF_TL_WOODS_RAMP_START, low enough that the terrain around
 * the fixture locations stays below the vertical floating origin
 * threshold (500 engine units) */
#define LF_TL_WOODS_WIDTH       (128)
#define LF_TL_WOODS_HEIGHT      (256)
#define LF_TL_WOODS_BASE        (10)
#define LF_TL_WOODS_LARGE       (10)
#define LF_TL_WOODS_RAMP_START  (90)

/* nature records lf_world_nature_layout() draws (1-31) all exist */
#define LF_TL_NATURE_RECORDS   (32)

/*
 * lf_tl_build_woods:
 * A @width x @height WOODS.WLD: pixel (x, y) has small height
 * MIN(@base + MAX(x - LF_TL_WOODS_RAMP_START, 0), 255) (a ramp rising
 * eastward) and all 25 relief samples equal to @large.  Pixels beyond the grid clamp to its edge.
 */
GBytes *
lf_tl_build_woods(
	guint  width,
	guint  height,
	guint8 base,
	guint8 large
);

/*
 * lf_tl_make_overworld:
 * @root: an existing directory
 *
 * lf_tl_make_world(@root, NULL) plus what the streamed overworld needs:
 * WOODS.WLD from lf_tl_build_woods(LF_TL_WOODS_WIDTH,
 * LF_TL_WOODS_HEIGHT, LF_TL_WOODS_BASE, LF_TL_WOODS_LARGE) and a
 * TEXTURE.504 of LF_TL_NATURE_RECORDS records of 8 x 16, so every
 * nature flat of the woodland climate resolves.  lf_tl_make_world()
 * itself is unchanged.
 * Returns: the ARENA2 path; free with g_free()
 */
gchar *
lf_tl_make_overworld(const gchar *root);

/*
 * lf_tl_make_spaces_world:
 * @root: an existing directory
 *
 * The world LfWorld's space tests walk through (M2, U2.4):
 * lf_tl_make_overworld(@root) plus lf_td_add_interior_data() (its
 * ARCH3D.BSA extended with model 31000, a plain quad), and
 * BLOCKS.BSA rewritten so every RMB block is lf_tb_rmb_interior(TRUE)
 * (building 1, a tavern, has an interior with an enter marker) while
 * the dungeon blocks stay lf_tb_rdb(1000, 0) (a start marker in the
 * entrance block, no enter marker).  "Castle Test" at (101, 200) has
 * the dungeon; "Sentinel Docks" at (100, 200) the buildings.
 * Returns: the ARENA2 path; free with g_free()
 */
gchar *
lf_tl_make_spaces_world(const gchar *root);

G_END_DECLS

#endif /* LF_TEST_WORLD_H */
