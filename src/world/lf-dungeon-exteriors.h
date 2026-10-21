/*
 * lf-dungeon-exteriors.h - dungeon exteriors that match the dungeon
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.1).  Our own rule for world.dungeon-exteriors = matched.
 * No Fixed Dungeon Exteriors file is read.  See
 * docs/world/dungeon-exteriors.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_DUNGEON_EXTERIORS_H
#define LF_DUNGEON_EXTERIORS_H

#include <glib.h>
#include "lf-enums.h"
#include "config/lf-config.h"
#include "formats/lf-maps-file.h"
#include "formats/lf-blocks-file.h"
#include "formats/lf-block.h"
#include "world/lf-climate.h"
#include "world/lf-location-builder.h"
#include "worlddata/lf-world-data.h"

G_BEGIN_DECLS

/**
 * LfDungeonExteriorChoice:
 * @LF_DUNGEON_EXTERIOR_KEEP: draw the block the location already names
 * @LF_DUNGEON_EXTERIOR_REPLACE: draw the block named by the out parameter
 * @LF_DUNGEON_EXTERIOR_HIDE: draw no exterior block
 *
 * What lf_dungeon_exteriors_select() decided for one block.  Nicks:
 * "keep", "replace", "hide".
 */
typedef enum {
	LF_DUNGEON_EXTERIOR_KEEP,
	LF_DUNGEON_EXTERIOR_REPLACE,
	LF_DUNGEON_EXTERIOR_HIDE
} LfDungeonExteriorChoice;

GType lf_dungeon_exterior_choice_get_type(void) G_GNUC_CONST;
#define LF_TYPE_DUNGEON_EXTERIOR_CHOICE (lf_dungeon_exterior_choice_get_type())

/**
 * lf_dungeon_exterior_preferred_name:
 * @location: a location
 * @climate: the climate the exterior is built in
 *
 * The block name the matched rule would use for @location: a vanilla
 * RMB prefix taken from the dungeon's name, else its dungeon type, the
 * dungeon letter D and @climate's letter, number 00.  A castle is
 * =CASTDL00.RMB= in a temperate climate.  The name is the rule's
 * preference only; lf_dungeon_exteriors_select() decides whether the
 * location keeps the block it already has.
 *
 * Returns: (transfer full) (nullable): the preferred name
 */
gchar *
lf_dungeon_exterior_preferred_name(
	LfLocation     *location,
	LfClimateBase   climate
);

/**
 * lf_dungeon_exteriors_select:
 * @location: a location
 * @blocks: (nullable): BLOCKS.BSA, used to see which preferred names exist
 * @world_data: (nullable): mounted world data; a location or block
 *   override keeps the location's own block name
 * @mode: =classic= keeps every block name
 * @climate: the climate the exterior is built in
 * @from_ship: %TRUE when the player is at a ship's helm
 * @x: block column
 * @y: block row
 * @out_name: (out) (optional) (transfer full): the replacement block
 *   name when the result is %LF_DUNGEON_EXTERIOR_REPLACE
 *
 * =matched= picks a block of the game's own set that agrees with the
 * dungeon's type and name, searching BLOCKS.BSA (dungeon letter, then
 * the town letter, the climate's letter first, numbers 00 to 09, then
 * the other climate letters).  Privateer's Hold is left as it is.  The
 * Mantellan Crux entrance is hidden from a ship, even when a pack has
 * replaced the location and even when the location record has no
 * dungeon.  A name the archive does not hold falls back to the block
 * the location already names.
 *
 * Returns: which block to draw
 */
LfDungeonExteriorChoice
lf_dungeon_exteriors_select(
	LfLocation               *location,
	LfBlocksFile             *blocks,
	LfWorldData              *world_data,
	LfDungeonExteriorMode     mode,
	LfClimateBase             climate,
	gboolean                  from_ship,
	guint                     x,
	guint                     y,
	gchar                   **out_name
);

/**
 * lf_dungeon_exteriors_take_block:
 * @blocks: BLOCKS.BSA
 * @location: a location
 * @x: block column
 * @y: block row
 * @mode: =classic= or =matched=
 * @climate: the climate the exterior is built in
 * @from_ship: %TRUE when the player is at a ship's helm
 * @out_block: (out) (transfer full): the block to draw, or %NULL when
 *   the block is hidden
 * @out_replace_ground: (out) (optional): %TRUE when the chosen block's
 *   climate letter is not @climate's, so the ground tiles should be the
 *   location climate's grass
 * @error: return location for a #GError
 *
 * lf_dungeon_exteriors_select() plus the block load the location builder
 * already does, including a location-specific world-data variant.
 *
 * Returns: %TRUE on success, including a hidden block (@out_block is
 *   %NULL).  %FALSE when the block that should be drawn is missing.
 */
gboolean
lf_dungeon_exteriors_take_block(
	LfBlocksFile             *blocks,
	LfLocation               *location,
	guint                     x,
	guint                     y,
	LfDungeonExteriorMode     mode,
	LfClimateBase             climate,
	gboolean                  from_ship,
	LfRmbBlock              **out_block,
	gboolean                 *out_replace_ground,
	GError                  **error
);

/**
 * lf_build_options_apply_exteriors:
 * @options: build options already initialized
 * @config: (nullable): reads =world.dungeon-exteriors=; %NULL leaves
 *   =classic=
 * @from_ship: %TRUE when the player is at a ship's helm
 *
 * Copies the exterior mode and the ship flag onto @options.  The ground
 * replacement flag is left alone (the builder sets it per block).
 */
void
lf_build_options_apply_exteriors(
	LfBuildOptions *options,
	LfConfig       *config,
	gboolean        from_ship
);

G_END_DECLS

#endif /* LF_DUNGEON_EXTERIORS_H */
