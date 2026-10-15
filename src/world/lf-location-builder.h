/*
 * lf-location-builder.h - lay out RMB city blocks and whole locations
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_LOCATION_BUILDER_H
#define LF_LOCATION_BUILDER_H

#include <glib-object.h>
#include "lf-types.h"
#include "world/lf-scene.h"
#include "world/lf-climate.h"
#include "formats/lf-block.h"
#include "formats/lf-blocks-file.h"
#include "formats/lf-maps-file.h"

G_BEGIN_DECLS

/**
 * LF_RMB_SIDE:
 *
 * Edge length of one RMB block in engine units (4096 Daggerfall units).
 */
#define LF_RMB_SIDE (4096.0f * LF_WORLD_SCALE)

/**
 * LF_RMB_TILE_SIDE:
 *
 * Edge length of one ground tile in engine units (256 Daggerfall units).
 */
#define LF_RMB_TILE_SIDE (256.0f * LF_WORLD_SCALE)

/**
 * LfBuildOptions:
 * @climate: climate used for texture swaps and the ground archive
 * @season: season used for texture swaps
 * @nature: nature billboard set
 * @ground: add the tiled ground plane
 * @apply_climate: swap model textures for @climate and @season
 *
 * Choices shared by the location, dungeon and interior builders.
 * Initialize with lf_build_options_init() or
 * lf_build_options_from_climate().
 */
typedef struct {
	LfClimateBase    climate;
	LfClimateSeason  season;
	LfClimateNature  nature;
	gboolean         ground;
	gboolean         apply_climate;
} LfBuildOptions;

/**
 * lf_build_options_init:
 * @options: (out caller-allocates): options to fill
 *
 * Temperate summer, temperate woodland, ground on, climate swaps on.
 */
void
lf_build_options_init(LfBuildOptions *options);

/**
 * lf_build_options_from_climate:
 * @options: (out caller-allocates): options to fill
 * @settings: a location's climate settings
 * @season: the season to build for
 */
void
lf_build_options_from_climate(
	LfBuildOptions          *options,
	const LfClimateSettings *settings,
	LfClimateSeason          season
);

/**
 * lf_location_builder_add_rmb:
 * @scene: the scene to fill
 * @block: an RMB city block
 * @layout_x: block column in the location grid
 * @layout_y: block row in the location grid
 * @options: build options
 * @error: return location for a #GError
 *
 * Adds one block exactly as Daggerfall Unity's RMBLayout does: building
 * models (each sub-record placed and rotated, its models placed inside
 * it), block props, block and building flats, nature flats from the
 * ground scenery, light markers, and the 16 x 16 tiled ground.
 *
 * Scene geometry (M2): models, props and the ground are appended to the
 * scene's collision sink; every door face becomes an
 * %LF_SCENE_OBJECT_KIND_STATIC_DOOR, building doors with the
 * #LfBuildingKey (@layout_x, @layout_y, record, door index).  Load ids
 * are scoped by the block name (lf_location_builder_build() prefixes the
 * location; see docs/world/scene.org).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_location_builder_add_rmb(
	LfScene               *scene,
	LfRmbBlock            *block,
	gint                   layout_x,
	gint                   layout_y,
	const LfBuildOptions  *options,
	GError               **error
);

/**
 * lf_location_builder_build:
 * @scene: the scene to fill
 * @blocks: BLOCKS.BSA
 * @location: a location with an exterior
 * @options: build options
 * @error: return location for a #GError
 *
 * Lays out every block of the location's width x height grid, resolving
 * names with lf_blocks_file_check_name() as DFU does, and records the
 * grid centre as a %LF_SCENE_MARKER_START.  Emits nothing on the hook
 * bus itself; callers emit %LF_HOOK_LOCATION_ENTER when the player
 * arrives.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_location_builder_build(
	LfScene               *scene,
	LfBlocksFile          *blocks,
	LfLocation            *location,
	const LfBuildOptions  *options,
	GError               **error
);

G_END_DECLS

#endif /* LF_LOCATION_BUILDER_H */
