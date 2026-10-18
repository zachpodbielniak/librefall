/*
 * lf-dungeon-builder.h - lay out RDB dungeon blocks and whole dungeons
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_DUNGEON_BUILDER_H
#define LF_DUNGEON_BUILDER_H

#include <glib-object.h>
#include "lf-types.h"
#include "world/lf-scene.h"
#include "world/lf-location-builder.h"

G_BEGIN_DECLS

/**
 * LF_RDB_SIDE:
 *
 * Edge length of one RDB dungeon block in engine units (2048 Daggerfall
 * units).
 */
#define LF_RDB_SIDE (2048.0f * LF_WORLD_SCALE)

/**
 * LF_DUNGEON_EXIT_DOOR_MODEL:
 *
 * Model id of dungeon exit doors; only the starting block keeps them.
 */
#define LF_DUNGEON_EXIT_DOOR_MODEL (70300)

/**
 * lf_dungeon_default_texture_table:
 *
 * Returns: (transfer none) (array fixed-size=6): the classic default
 *   dungeon texture table { 119, 120, 122, 123, 124, 168 }
 */
const gint *
lf_dungeon_default_texture_table(void);

/**
 * lf_dungeon_builder_add_rdb:
 * @scene: the scene to fill
 * @block: an RDB dungeon block
 * @block_x: block X in the dungeon grid
 * @block_z: block Z in the dungeon grid
 * @starting_block: whether this is the entrance block (keeps exit doors
 *   and its start markers)
 * @texture_table: (nullable) (array fixed-size=6): dungeon texture table,
 *   %NULL for the default
 * @options: (nullable): build options (climate offset for doors)
 * @error: return location for a #GError
 *
 * Adds one block as Daggerfall Unity's RDBLayout does: every model of
 * every object root (positioned, then rotated Z, X, Y), flats placed by
 * their centre, and markers for lights and the editor start/enter flats
 * (TEXTURE.199 records 10 and 8), which are not drawn.  Start markers
 * and enter markers are recorded only for the starting block, as DaggerfallDungeon only
 * takes the player start from the entrance block (most RDB blocks carry
 * start flats).
 *
 * Scene geometry (M2): static models are appended to the scene's
 * collision sink (the exit door and tapestries are drawn only, as DFU
 * gives them no collider); action doors ("DOR", "DDR", "NEW", "CAV")
 * become %LF_SCENE_OBJECT_KIND_DOOR objects with their lock level,
 * models with an action record and the flats an action chain needs
 * become %LF_SCENE_OBJECT_KIND_ACTION objects with resolved
 * #LfSceneObjectAction records, and every door face becomes an
 * %LF_SCENE_OBJECT_KIND_STATIC_DOOR (the exit door's face is
 * %LF_STATIC_DOOR_TYPE_DUNGEON_EXIT).  Load ids are
 * lf_scene_object_make_load_id (block name, @block_x << 16 | @block_z
 * (16 bits each), object position), so repeated blocks never clash.
 * Enemies and treasure are added by later systems.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_dungeon_builder_add_rdb(
	LfScene               *scene,
	LfRdbBlock            *block,
	gint                   block_x,
	gint                   block_z,
	gboolean               starting_block,
	const gint            *texture_table,
	const LfBuildOptions  *options,
	GError               **error
);

/**
 * lf_dungeon_builder_build:
 * @scene: the scene to fill
 * @blocks: BLOCKS.BSA
 * @location: a location with a dungeon
 * @texture_table: (nullable) (array fixed-size=6): dungeon texture table
 * @options: (nullable): build options
 * @error: return location for a #GError
 *
 * Lays out every block of the location's dungeon.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_dungeon_builder_build(
	LfScene               *scene,
	LfBlocksFile          *blocks,
	LfLocation            *location,
	const gint            *texture_table,
	const LfBuildOptions  *options,
	GError               **error
);

/**
 * lf_dungeon_builder_build_layout:
 * @scene: the scene to fill
 * @blocks: BLOCKS.BSA
 * @location: the location the layout belongs to (names in errors)
 * @layout: (array length=n_layout): the blocks to lay out
 * @n_layout: blocks in @layout
 * @texture_table: (nullable) (array fixed-size=6): dungeon texture table
 * @options: (nullable): build options
 * @error: return location for a #GError
 *
 * lf_dungeon_builder_build() with a layout other than the location's
 * (M12 delves).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_dungeon_builder_build_layout(
	LfScene               *scene,
	LfBlocksFile          *blocks,
	LfLocation            *location,
	const LfDungeonBlock  *layout,
	guint                  n_layout,
	const gint            *texture_table,
	const LfBuildOptions  *options,
	GError               **error
);

G_END_DECLS

#endif /* LF_DUNGEON_BUILDER_H */
