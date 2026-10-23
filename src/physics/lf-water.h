/*
 * lf-water.h - dungeon water: per block water planes the player swims in
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Movement lane.  Ports the water level handling of Daggerfall Unity's
 * DaggerfallBillboard (the start marker's water level), DaggerfallDungeon
 * and RDBLayout.AddWater (one water plane per block), PlayerEnterExit
 * (swimming and submerged tests) and UnderwaterFog (Daggerfall Unity,
 * Copyright (c) Daggerfall Workshop, MIT License; see docs/licenses.org
 * and docs/physics/water.org).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WATER_H
#define LF_WATER_H

#include <glib-object.h>
#include "lf-types.h"
#include "formats/lf-block.h"
#include "formats/lf-blocks-file.h"
#include "formats/lf-maps-file.h"
#include "physics/lf-motor-types.h"

G_BEGIN_DECLS

/**
 * LF_WATER_LEVEL_NONE:
 *
 * The classic water level of a block without water (DFU's 10000).
 */
#define LF_WATER_LEVEL_NONE (10000)

/**
 * LF_WATER_SWIM_OFFSET:
 *
 * The player swims while capsule centre + this offset is below the
 * surface: Daggerfall Unity compares centre + 50 classic units - 0.95
 * (its centre is 0.95 above classic's eye reference).
 */
#define LF_WATER_SWIM_OFFSET (0.30f)

/**
 * LF_WATER_SUBMERGED_OFFSET:
 *
 * The head is under water (breath runs out) while capsule centre + this
 * offset is below the surface (centre + 76 classic units - 0.95).
 */
#define LF_WATER_SUBMERGED_OFFSET (0.95f)

/**
 * LF_WATER_SURFACE_OFFSET:
 *
 * A swimmer rises no further once capsule centre + this offset reaches
 * the surface (LevitateMotor: centre + 50 classic units - 0.93).
 */
#define LF_WATER_SURFACE_OFFSET (0.32f)

/**
 * LF_WATER_SHALLOW_OFFSET:
 *
 * Wading (shallow splash footsteps) while capsule centre - this offset is
 * below the surface (PlayerFootsteps: centre - 0.57).
 */
#define LF_WATER_SHALLOW_OFFSET (0.57f)

#define LF_TYPE_WATER (lf_water_get_type())

G_DECLARE_FINAL_TYPE(LfWater, lf_water, LF, WATER, GObject)

/**
 * LfWater:
 *
 * The water of the active space: axis-aligned regions in engine X/Z,
 * each with the engine Y of its surface.  A dungeon has one region per
 * RDB block whose start marker carries a water level (classic water
 * fills the whole block below its level); lf_water_new_for_dungeon()
 * builds them as DaggerfallDungeon lays the blocks out.  Regions follow
 * floating origin shifts through lf_water_translate().
 *
 * #LfPlayerMotor asks lf_water_get_surface() every step; #LfMovement
 * rebuilds the water when the world changes space; #LfWaterRenderer
 * draws the surfaces.  Headless, single-threaded.
 */

/**
 * lf_water_new:
 *
 * Returns: (transfer full): water without regions (nothing is wet)
 */
LfWater *
lf_water_new(void);

/**
 * lf_water_new_for_dungeon:
 * @blocks: BLOCKS.BSA
 * @location: a location with a dungeon
 * @error: return location for a #GError
 *
 * One region per dungeon block with water, laid out as
 * lf_dungeon_builder_build() places the blocks (block (X, Z) covers
 * engine X in [X, X + 1] and Z in [-(Z + 1), -Z] times %LF_RDB_SIDE).
 *
 * Returns: (transfer full) (nullable): the dungeon's water (possibly
 *   without regions), %NULL with @error set when the location has no
 *   dungeon or a block is missing
 */
LfWater *
lf_water_new_for_dungeon(
	LfBlocksFile  *blocks,
	LfLocation    *location,
	GError       **error
);

/**
 * lf_water_rdb_block_level:
 * @block: an RDB block
 *
 * DaggerfallBillboard: the block's start marker (TEXTURE.199 record 10)
 * carries the water level as its sound index; a level is -8 * sound
 * index classic units, 0 means no water.
 *
 * Returns: the classic water level, %LF_WATER_LEVEL_NONE without water
 */
gint
lf_water_rdb_block_level(LfRdbBlock *block);

/**
 * lf_water_level_to_engine:
 * @level: a classic water level other than %LF_WATER_LEVEL_NONE
 *
 * RDBLayout.AddWater: the surface lies at -level classic units, engine
 * Y = -level * %LF_WORLD_SCALE.
 *
 * Returns: the engine Y of the surface
 */
gfloat
lf_water_level_to_engine(gint level);

/**
 * lf_water_add_region:
 * @self: an #LfWater
 * @x0: smallest engine X
 * @z0: smallest engine Z
 * @x1: largest engine X (greater than @x0)
 * @z1: largest engine Z (greater than @z0)
 * @surface_y: engine Y of the surface
 * @level: the classic level it came from (informational, saved by
 *   nobody; %LF_WATER_LEVEL_NONE for synthetic water)
 *
 * Adds a water volume: everything inside the rectangle below
 * @surface_y is water.  Non-finite or empty rectangles are ignored.
 */
void
lf_water_add_region(
	LfWater *self,
	gfloat   x0,
	gfloat   z0,
	gfloat   x1,
	gfloat   z1,
	gfloat   surface_y,
	gint     level
);

/**
 * lf_water_clear:
 * @self: an #LfWater
 *
 * Removes every region.
 */
void
lf_water_clear(LfWater *self);

/**
 * LF_WATER_INLAND_LEVEL:
 *
 * pack-behaviours: the level the regions of streamed inland water carry
 * (World of Daggerfall's rivers and ponds, the raised water of harbours
 * and streams; lf_movement_lay_inland_water()), so they can be told from
 * a dungeon's and the sea's.
 */
#define LF_WATER_INLAND_LEVEL (-777777)

/**
 * lf_water_remove_level:
 * @self: an #LfWater
 * @level: a level (as given to lf_water_add_region())
 *
 * Removes every region of @level.
 *
 * Returns: the regions removed
 */
guint
lf_water_remove_level(
	LfWater *self,
	gint     level
);

/**
 * lf_water_count_level:
 * @self: an #LfWater
 * @level: a level
 *
 * Returns: the regions of @level
 */
guint
lf_water_count_level(
	LfWater *self,
	gint     level
);

/**
 * lf_water_get_region_count:
 * @self: an #LfWater
 *
 * Returns: the number of regions
 */
guint
lf_water_get_region_count(LfWater *self);

/**
 * lf_water_get_region:
 * @self: an #LfWater
 * @index: a region index
 * @bounds: (out caller-allocates) (array fixed-size=4) (optional): x0,
 *   z0, x1, z1
 * @surface_y: (out) (optional): engine Y of the surface
 * @level: (out) (optional): the classic level
 *
 * Returns: %FALSE when @index is out of range
 */
gboolean
lf_water_get_region(
	LfWater *self,
	guint    index,
	gfloat  *bounds,
	gfloat  *surface_y,
	gint    *level
);

/**
 * lf_water_get_surface:
 * @self: an #LfWater
 * @position: (array fixed-size=3): an engine position (only X and Z
 *   are read)
 * @surface_y: (out) (optional): engine Y of the water surface there
 *
 * The highest surface of the regions containing @position in X/Z.
 *
 * Returns: %TRUE when there is water at @position's X/Z
 */
gboolean
lf_water_get_surface(
	LfWater      *self,
	const gfloat *position,
	gfloat       *surface_y
);

/**
 * lf_water_get_depth_at:
 * @self: an #LfWater
 * @feet: (array fixed-size=3): capsule feet
 * @height: capsule height
 *
 * Daggerfall Unity's tests of the capsule centre against the surface
 * (the `LF_WATER_*_OFFSET` constants).
 *
 * Returns: how deep a capsule of @height standing at @feet is in water
 */
LfWaterDepth
lf_water_get_depth_at(
	LfWater      *self,
	const gfloat *feet,
	gfloat        height
);

/**
 * lf_water_classify_depth:
 * @feet_y: engine Y of a capsule's feet
 * @height: the capsule's height
 * @surface_y: engine Y of the water surface over it
 *
 * Daggerfall Unity's comparisons of the capsule centre with the water
 * level (the `LF_WATER_*_OFFSET` constants), for any source of water.
 *
 * Returns: how deep the capsule is
 */
LfWaterDepth
lf_water_classify_depth(
	gfloat feet_y,
	gfloat height,
	gfloat surface_y
);

/**
 * lf_water_get_fog_factor:
 * @self: an #LfWater
 * @eye: (array fixed-size=3): camera position
 *
 * UnderwaterFog.UpdateFog: DFU compares camera Y + 50 classic units -
 * 0.95 against a band 0.36 .. 0.38 above the surface, so the blend is 0
 * with the eye more than 0.08 above the water, 1 from 0.06 above it
 * down, and linear in between.
 *
 * Returns: the underwater fog blend, 0..1
 */
gfloat
lf_water_get_fog_factor(
	LfWater      *self,
	const gfloat *eye
);

/**
 * lf_water_translate:
 * @self: an #LfWater
 * @offset: (array fixed-size=3): floating origin shift
 */
void
lf_water_translate(
	LfWater      *self,
	const gfloat *offset
);

G_END_DECLS

#endif /* LF_WATER_H */
