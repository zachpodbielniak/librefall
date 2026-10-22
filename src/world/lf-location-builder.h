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
#include "lf-enums.h"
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
 * LfBuildingTintFunc:
 * @location: the location's name
 * @block_x: the building's block column
 * @block_y: the building's block row
 * @record: the building's subrecord index
 * @rgb: (out caller-allocates) (array fixed-size=3): the colour its models
 *   are multiplied by, when the function returns %TRUE
 * @user_data: the data in #LfBuildOptions
 *
 * Asks whether one building of a location is drawn tinted (a wrecked
 * building drawn burnt; lf_living_wrecked_tint()).  Called on the
 * thread that builds the scene.
 *
 * Returns: %TRUE when @rgb was filled
 */
typedef gboolean (*LfBuildingTintFunc) (const gchar *location,
                                        guint        block_x,
                                        guint        block_y,
                                        guint        record,
                                        guint8      *rgb,
                                        gpointer     user_data);

/**
 * LfBuildOptions:
 * @climate: climate used for texture swaps and the ground archive
 * @season: season used for texture swaps
 * @nature: nature billboard set
 * @ground: add the tiled ground plane
 * @apply_climate: swap model textures for @climate and @season
 * @location_name: (nullable): the location's name, set by
 *   lf_location_builder_build() for @building_tint
 * @building_tint: (nullable) (scope notified): a building's tint (burnt
 *   buildings), %NULL for none
 * @building_tint_data: the data for @building_tint
 * @exterior_mode: how a dungeon exterior block is chosen (M23);
 *   =classic= keeps the block the location names
 * @from_ship: %TRUE when the player is at a ship's helm, so the
 *   Mantellan Crux entrance is not drawn in =matched= mode
 * @replace_foreign_ground: %TRUE to draw every ground tile as the
 *   location climate's grass; the location builder sets this for one
 *   block whose climate letter is not @climate's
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
	const gchar     *location_name;
	LfBuildingTintFunc building_tint;
	gpointer         building_tint_data;
	LfDungeonExteriorMode exterior_mode;
	gboolean         from_ship;
	gboolean         replace_foreign_ground;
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
 * lf_location_builder_add_rmb_at:
 * @scene: the scene to fill
 * @block: an RMB city block
 * @unity_origin: the block's origin (its south-west corner at ground
 *   level) as a Unity-space matrix of the scene frame; it may turn and
 *   scale the block
 * @scope: (nullable): the load id scope (the block name when %NULL)
 * @decorative: %TRUE for a block nobody enters: no static doors and no
 *   editor markers (World of Daggerfall's farms and docks,
 *   docs/world/wod-locations.org)
 * @options: build options
 * @error: return location for a #GError
 *
 * As lf_location_builder_add_rmb(), with the block placed by
 * @unity_origin instead of a layout grid position: models, props,
 * flats, nature and (with @options' ground) the ground plane all go
 * through the same matrix.  Building doors of a placed block carry the
 * building key of layout position (0, 0).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_location_builder_add_rmb_at(
	LfScene               *scene,
	LfRmbBlock            *block,
	const LfTransform     *unity_origin,
	const gchar           *scope,
	gboolean               decorative,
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
