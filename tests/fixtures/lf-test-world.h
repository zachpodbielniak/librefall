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

G_END_DECLS

#endif /* LF_TEST_WORLD_H */
