/*
 * lf-dungeon-variants.h - dungeon texture tables, smaller layouts, the
 *                         main story dungeons
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ports Daggerfall Unity's DungeonTextureTables (RandomTextureTableClassic,
 * RandomTextureTableAlternate), DaggerfallDungeon.IsMainStoryDungeon and
 * UseLocationDungeonTextureTable, and MapsFile's ExperimentalSmallerDungeons
 * (MIT).  See docs/world/dungeon-variants.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_DUNGEON_VARIANTS_H
#define LF_DUNGEON_VARIANTS_H

#include <glib.h>
#include "lf-enums.h"
#include "formats/lf-maps-file.h"

G_BEGIN_DECLS

/**
 * LF_DUNGEON_SMALLER_THRESHOLD:
 *
 * Blocks of the smallest viable dungeon (one interior block and four
 * border blocks); dungeons of this many blocks or fewer are never cut.
 */
#define LF_DUNGEON_SMALLER_THRESHOLD (5)

/**
 * lf_dungeon_is_main_story:
 * @map_id: a location's full map id (#LfLocationSummary.map_id)
 *
 * The fourteen main story dungeons (Privateer's Hold, Wayrest,
 * Daggerfall, Sentinel, Orsinium, Shedungent, Scourg Barrow, Woodborne
 * Hall, the Mantellan Crux, Lysandus' Tomb, Castle Necromoghan,
 * Tristore Laboratory, Castle Llugwych, Direnni Tower), which keep
 * their classic textures and layouts in every mode.
 *
 * Returns: whether @map_id is one of them
 */
gboolean
lf_dungeon_is_main_story(gint32 map_id);

/**
 * lf_dungeon_texture_table_classic:
 * @seed: the dungeon record's location id (its classic seed)
 * @climate: the CLIMATE.PAK value at the dungeon (#LfClimate), or -1
 * @climate_based: %FALSE for classic's own choice of texture set by
 *   climate (swamp and woodland sets unused), %TRUE for Daggerfall
 *   Unity's climate-based choice
 * @out_table: (out caller-allocates) (array fixed-size=6): the table
 *
 * Classic Daggerfall's dungeon texture table: five entries drawn from
 * the climate's archive set with the classic random stream seeded by
 * @seed, the sixth the climate's sewer archive.  Without a climate
 * (-1, or a value outside CLIMATE.PAK's) the default table
 * (lf_dungeon_default_texture_table()).
 */
void
lf_dungeon_texture_table_classic(
	guint32   seed,
	gint      climate,
	gboolean  climate_based,
	gint     *out_table
);

/**
 * lf_dungeon_texture_table_alternate:
 * @seed: a seed (the dungeon's map id)
 * @out_table: (out caller-allocates) (array fixed-size=6): the table
 *
 * Daggerfall Unity's randomized table: each entry any of the 24 dungeon
 * texture archives, the last always a sewer archive.  Daggerfall Unity
 * draws with Unity's random generator; this draws the same choices
 * from an #LfRandom seeded with @seed, so a dungeon keeps its table but
 * the picks differ from Daggerfall Unity's.
 */
void
lf_dungeon_texture_table_alternate(
	guint32  seed,
	gint    *out_table
);

/**
 * lf_dungeon_texture_table_for_mode:
 * @mode: the `video.dungeon-textures` mode
 * @map_id: the dungeon's map id
 * @location_id: the dungeon record's location id
 * @climate: the CLIMATE.PAK value at the dungeon, or -1
 * @out_table: (out caller-allocates) (array fixed-size=6): the table
 *
 * DaggerfallDungeon.UseLocationDungeonTextureTable: the main story
 * dungeons classic unless @mode is "climate-all" or "random-all";
 * otherwise classic or climate-based for the first three modes and
 * randomized for the last two.
 */
void
lf_dungeon_texture_table_for_mode(
	LfDungeonTextureMode  mode,
	gint32                map_id,
	guint16               location_id,
	gint                  climate,
	gint                 *out_table
);

/**
 * lf_dungeon_texture_table_for_location:
 * @maps: (nullable): the MAPS.BSA reader, for the climate the player is
 *   in at the dungeon (MapsFile.GetClimateIndex, with its +1 column);
 *   %NULL falls back to the location's own climate sample
 * @location: a location with a dungeon
 * @mode: the `video.dungeon-textures` mode
 * @out_table: (out caller-allocates) (array fixed-size=6): the table
 *
 * lf_dungeon_texture_table_for_mode() for @location's map id, dungeon
 * location id and climate.
 */
void
lf_dungeon_texture_table_for_location(
	LfMapsFile           *maps,
	LfLocation           *location,
	LfDungeonTextureMode  mode,
	gint                 *out_table
);

/**
 * lf_dungeon_smaller_layout:
 * @blocks: (array length=n_blocks): a dungeon's classic layout
 * @n_blocks: blocks in @blocks
 * @map_id: the dungeon's map id
 * @out_n_blocks: (out): blocks returned
 *
 * MapsFile.GenerateSmallerDungeon: one interior block of the layout (the
 * starting block, at 0, 0) and four of its border blocks around it, all
 * picked with the classic random stream seeded with @map_id, so the
 * same dungeon is always cut the same way.  Each returned block is a
 * copy of one of @blocks (names point into @blocks' owner) with its
 * grid position and starting flag rewritten.
 *
 * Returns: (transfer full) (nullable) (array length=out_n_blocks): the
 *   smaller layout, or %NULL (with *@out_n_blocks 0) when the dungeon
 *   stays as it is: a main story dungeon, %LF_DUNGEON_SMALLER_THRESHOLD
 *   blocks or fewer, or no interior or no border block to pick
 */
LfDungeonBlock *
lf_dungeon_smaller_layout(
	const LfDungeonBlock *blocks,
	guint                 n_blocks,
	gint32                map_id,
	guint                *out_n_blocks
);

G_END_DECLS

#endif /* LF_DUNGEON_VARIANTS_H */
