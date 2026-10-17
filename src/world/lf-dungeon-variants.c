/*
 * lf-dungeon-variants.c - dungeon texture tables, smaller layouts, the
 *                         main story dungeons
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Portions ported from Daggerfall Unity (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop): DungeonTextureTables.cs,
 * DaggerfallDungeon.cs (IsMainStoryDungeon,
 * UseLocationDungeonTextureTable) and MapsFile.cs
 * (ExperimentalSmallerDungeons).  See docs/licenses.org and
 * docs/world/dungeon-variants.org.
 */

#include "librefall.h"

#include <string.h>

/* the classic dungeon sewer texture set (DFLocation.ClimateTextureSet) */
#define INTERIOR_SEWER (68)

/* TravelTimeCalculator.climateIndices: CLIMATE.PAK value - 223 */
static const guint8 climate_indices[10] = { 0, 0, 0, 1, 2, 3, 4, 5, 5, 5 };

/* RandomTextureTableClassic: which archive set each index picks */
static const guint8 climate_texture_archive_indices[10] = { 0, 0, 1, 4, 4, 0, 3, 3, 3, 0 };

/* the archive sets: classic's own, and the climate-based (index 2 unused) */
static const gint16 classic_archives[5] = { 19, 119, 319, 419, 119 };
static const gint16 climate_archives[5] = { 19, 119, 119, 319, 419 };

/* RandomTextureTableAlternate: the 24 dungeon texture archives */
static const gint alternate_valid[24] = {
	19, 20, 22, 23, 24, 68,
	119, 120, 122, 123, 124, 168,
	319, 320, 322, 323, 324, 368,
	419, 420, 422, 423, 424, 468
};
static const gint alternate_sewers[4] = { 68, 168, 368, 468 };

gboolean
lf_dungeon_is_main_story(gint32 map_id)
{
	switch (map_id) {
	case 187853213:   /* Daggerfall / Privateer's Hold */
	case 630439035:   /* Wayrest / Wayrest */
	case 1291010263:  /* Daggerfall / Daggerfall */
	case 6634853:     /* Sentinel / Sentinel */
	case 19021260:    /* Orsinium Area / Orsinium */
	case 728811286:   /* Wrothgarian Mountains / Shedungent */
	case 701948302:   /* Dragontail Mountains / Scourg Barrow */
	case 83032363:    /* Wayrest / Woodborne Hall */
	case 1001:        /* High Rock sea coast / Mantellan Crux */
	case 207828842:   /* Menevia / Lysandus' Tomb */
	case 9570447:     /* Daggerfall / Castle Necromoghan */
	case 2352284:     /* Betony / Tristore Laboratory */
	case 336619236:   /* Ykalon / Castle Llugwych */
	case 43196334:    /* Isle of Balfiera / Direnni Tower */
		return TRUE;
	default:
		return FALSE;
	}
}

void
lf_dungeon_texture_table_classic(
	guint32   seed,
	gint      climate,
	gboolean  climate_based,
	gint     *out_table
){
	g_autoptr(LfRandom) random = NULL;
	const gint16 *archives;
	gint classic_index;
	gint climate_index;
	gint set;
	guint i;

	g_return_if_fail(out_table != NULL);

	/* --- the climate: ocean dungeons count as swamp; none: default --- */
	if (climate == LF_CLIMATE_OCEAN)
		climate = LF_CLIMATE_SWAMP;
	if (climate < LF_CLIMATE_DESERT || climate > LF_CLIMATE_HAUNTED_WOODLANDS) {
		memcpy(out_table, lf_dungeon_default_texture_table(),
		       LF_DUNGEON_TEXTURE_TABLE_LENGTH * sizeof(gint));
		return;
	}
	classic_index = climate_indices[climate - LF_CLIMATE_OCEAN];
	climate_index = climate - LF_CLIMATE_DESERT;
	if (climate_based) {
		archives = climate_archives;
		set = climate_texture_archive_indices[climate_index];
	} else {
		archives = classic_archives;
		set = climate_texture_archive_indices[classic_index];
	}

	/*
	 * --- five archives of the set, the classic stream seeded with the
	 * location id; offset 2 does not exist and becomes 4.  Classic skips
	 * this loop for rainforests (set 1) and keeps the last dungeon's
	 * table, which Daggerfall Unity treats as a bug and fills anyway, as
	 * this does. ---
	 */
	random = lf_random_new(1);
	lf_random_classic_seed(random, seed);
	for (i = 0; i < 5; i++) {
		gint offset;

		offset = lf_random_classic_range(random, 0, 5);
		if (offset == 2)
			offset = 4;
		out_table[i] = archives[set] + offset;
	}
	out_table[5] = INTERIOR_SEWER + 100 * climate_texture_archive_indices[climate_index];
}

void
lf_dungeon_texture_table_alternate(
	guint32  seed,
	gint    *out_table
){
	g_autoptr(LfRandom) random = NULL;
	guint i;

	g_return_if_fail(out_table != NULL);

	random = lf_random_new((guint64)seed + 1);
	for (i = 0; i < LF_DUNGEON_TEXTURE_TABLE_LENGTH; i++)
		out_table[i] = alternate_valid[lf_random_range(random, 0, G_N_ELEMENTS(alternate_valid))];
	/* the sewer slot keeps a sewer archive: they hold more records */
	if (out_table[5] % 100 != INTERIOR_SEWER)
		out_table[5] = alternate_sewers[lf_random_range(random, 0, G_N_ELEMENTS(alternate_sewers))];
}

void
lf_dungeon_texture_table_for_mode(
	LfDungeonTextureMode  mode,
	gint32                map_id,
	guint16               location_id,
	gint                  climate,
	gint                 *out_table
){
	g_return_if_fail(out_table != NULL);

	/* the main story keeps classic's table unless "-all" overrides it */
	if (lf_dungeon_is_main_story(map_id) && mode != LF_DUNGEON_TEXTURE_MODE_CLIMATE_ALL &&
	    mode != LF_DUNGEON_TEXTURE_MODE_RANDOM_ALL) {
		lf_dungeon_texture_table_classic(location_id, climate, FALSE, out_table);
		return;
	}
	switch (mode) {
	case LF_DUNGEON_TEXTURE_MODE_CLIMATE:
	case LF_DUNGEON_TEXTURE_MODE_CLIMATE_ALL:
		lf_dungeon_texture_table_classic(location_id, climate, TRUE, out_table);
		break;
	case LF_DUNGEON_TEXTURE_MODE_RANDOM:
	case LF_DUNGEON_TEXTURE_MODE_RANDOM_ALL:
		lf_dungeon_texture_table_alternate((guint32)map_id, out_table);
		break;
	case LF_DUNGEON_TEXTURE_MODE_CLASSIC:
	default:
		lf_dungeon_texture_table_classic(location_id, climate, FALSE, out_table);
		break;
	}
}

void
lf_dungeon_texture_table_for_location(
	LfMapsFile           *maps,
	LfLocation           *location,
	LfDungeonTextureMode  mode,
	gint                 *out_table
){
	const LfLocationSummary *summary;
	const LfLocationRecordHeader *header;
	gint climate;

	g_return_if_fail(location != NULL);
	g_return_if_fail(out_table != NULL);

	summary = lf_location_get_summary(location);
	header = lf_location_get_dungeon_header(location);
	climate = maps != NULL
	          ? lf_maps_file_get_climate_index(maps, summary->map_pixel_x, summary->map_pixel_y)
	          : lf_location_get_climate_index(location);
	lf_dungeon_texture_table_for_mode(mode, summary->map_id, header != NULL ? header->location_id : 0,
	                                  climate, out_table);
}

/* a block of the classic layout is a border block when its name starts with B */
static gboolean
is_border(const LfDungeonBlock *block)
{
	return block->block_name != NULL && g_ascii_toupper(block->block_name[0]) == 'B';
}

/*
 * pick_block:
 * MapsFile.GetRandomBlock: one of the layout's border (or interior)
 * blocks, drawn with the classic stream (random_range(count)).
 */
static const LfDungeonBlock *
pick_block(
	const LfDungeonBlock *blocks,
	guint                 n_blocks,
	gboolean              border,
	LfRandom             *random
){
	guint count;
	guint pick;
	guint i;

	count = 0;
	for (i = 0; i < n_blocks; i++)
		if (is_border(&blocks[i]) == border)
			count++;
	if (count == 0)
		return NULL;
	pick = (guint)lf_random_classic_range(random, 0, (gint)count);
	for (i = 0; i < n_blocks; i++) {
		if (is_border(&blocks[i]) != border)
			continue;
		if (pick == 0)
			return &blocks[i];
		pick--;
	}
	return NULL;
}

LfDungeonBlock *
lf_dungeon_smaller_layout(
	const LfDungeonBlock *blocks,
	guint                 n_blocks,
	gint32                map_id,
	guint                *out_n_blocks
){
	static const struct {
		gint8    x;
		gint8    z;
		gboolean border;
	} cells[LF_DUNGEON_SMALLER_THRESHOLD] = {
		{ 0, 0, FALSE },    /* the central starting block */
		{ 0, -1, TRUE },    /* north border */
		{ -1, 0, TRUE },    /* west border */
		{ 1, 0, TRUE },     /* east border */
		{ 0, 1, TRUE }      /* south border */
	};
	g_autoptr(LfRandom) random = NULL;
	g_autofree LfDungeonBlock *layout = NULL;
	guint i;

	g_return_val_if_fail(out_n_blocks != NULL, NULL);
	g_return_val_if_fail(blocks != NULL || n_blocks == 0, NULL);

	*out_n_blocks = 0;
	if (lf_dungeon_is_main_story(map_id) || n_blocks <= LF_DUNGEON_SMALLER_THRESHOLD)
		return NULL;

	/* --- the same cut every time: the classic stream seeded with the map id --- */
	random = lf_random_new(1);
	lf_random_classic_seed(random, (guint32)map_id);
	layout = g_new0(LfDungeonBlock, LF_DUNGEON_SMALLER_THRESHOLD);
	for (i = 0; i < LF_DUNGEON_SMALLER_THRESHOLD; i++) {
		const LfDungeonBlock *source;

		source = pick_block(blocks, n_blocks, cells[i].border, random);
		if (source == NULL)
			return NULL;
		layout[i] = *source;
		layout[i].x = cells[i].x;
		layout[i].z = cells[i].z;
		layout[i].is_starting_block = i == 0;
	}
	*out_n_blocks = LF_DUNGEON_SMALLER_THRESHOLD;
	return (LfDungeonBlock *)g_steal_pointer(&layout);
}
