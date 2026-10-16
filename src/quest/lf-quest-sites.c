/*
 * lf-quest-sites.c - where quest places, persons, items and foes go
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ports the site helpers of Daggerfall Unity's Questing/Place.cs
 * (CollectQuestSitesOfBuildingType's type sets, IsDungeonType,
 * CollectDungeonIndicesOfType, EnumerateBuildingQuestMarkers,
 * EnumerateDungeonQuestMarkers, IsPlayerAtBuildingType) and
 * Utility/RMBLayout.cs (GetLocationBuildingData, GetBuildingData,
 * IsNamedBuilding, IsResidence); MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop.  Everything is read from the user's MAPS.BSA and
 * BLOCKS.BSA through the format readers.
 */

#include "librefall.h"
#include "quest/lf-quest-sites-private.h"

/* Place.cs: validBuildingTypes, validHouseTypes, validShopTypes */
static const gint valid_types[] = { 0, 2, 3, 5, 6, 8, 9, 11, 12, 13, 14, 15, 17, 18, 19, 20 };
static const gint house_types[] = { 17, 18, 19, 20 };
static const gint shop_types[] = { 0, 2, 5, 6, 7, 8, 9, 12, 13 };

/* the side of an RDB block in Daggerfall units */
#define RDB_SIDE_UNITS (2048)

LfQuestSiteBuilding *
lf_quest_site_building_new(
	guint block_x,
	guint block_y,
	guint record,
	gint  building_type
){
	LfQuestSiteBuilding *building;

	building = g_new0(LfQuestSiteBuilding, 1);
	building->block_x = block_x;
	building->block_y = block_y;
	building->record = record;
	building->key = lf_building_directory_make_key(block_x, block_y, record);
	building->building_type = building_type;
	building->spawn_markers = g_array_new(FALSE, FALSE, sizeof(LfQuestMarker));
	building->item_markers = g_array_new(FALSE, FALSE, sizeof(LfQuestMarker));
	return building;
}

void
lf_quest_site_building_free(LfQuestSiteBuilding *building)
{
	if (building == NULL)
		return;
	g_array_unref(building->spawn_markers);
	g_array_unref(building->item_markers);
	g_free(building);
}

gboolean
lf_quest_site_building_has_markers(const LfQuestSiteBuilding *building)
{
	g_return_val_if_fail(building != NULL, FALSE);

	return building->spawn_markers->len > 0 || building->item_markers->len > 0;
}

static gboolean
in_set(
	gint        value,
	const gint *set,
	guint       n
){
	guint i;

	for (i = 0; i < n; i++) {
		if (set[i] == value)
			return TRUE;
	}
	return FALSE;
}

gboolean
lf_quest_sites_type_matches(
	gint building_type,
	gint wanted
){
	switch (wanted) {
	case LF_QUEST_SITES_ANY_VALID:
		return in_set(building_type, valid_types, G_N_ELEMENTS(valid_types));
	case LF_QUEST_SITES_ANY_HOUSE:
		return in_set(building_type, house_types, G_N_ELEMENTS(house_types));
	case LF_QUEST_SITES_ANY_SHOP:
		return in_set(building_type, shop_types, G_N_ELEMENTS(shop_types));
	default:
		return building_type == wanted;
	}
}

gint
lf_quest_sites_wanted_type(
	gint p2,
	gint p3
){
	if (p2 >= 0)
		return p2;
	switch (p3) {
	case 1:  return LF_QUEST_SITES_ANY_HOUSE;
	case 2:  return LF_QUEST_SITES_ANY_SHOP;
	default: return LF_QUEST_SITES_ANY_VALID;
	}
}

/*
 * IsPlayerAtBuildingType: p2 -1 is a wildcard by p3; a guild hall
 * matches any hall with p3 0, else the hall's faction must be p3.
 */
gboolean
lf_quest_sites_player_at_building_type(
	gint building_type,
	gint building_faction,
	gint p2,
	gint p3
){
	if (p2 == -1) {
		switch (p3) {
		case 0:  return in_set(building_type, valid_types, G_N_ELEMENTS(valid_types));
		case 1:  return in_set(building_type, house_types, G_N_ELEMENTS(house_types));
		case 2:  return in_set(building_type, shop_types, G_N_ELEMENTS(shop_types));
		default: return FALSE;
		}
	}
	if (p2 == (gint)LF_BUILDING_TYPE_GUILD_HALL) {
		if (building_type != p2)
			return FALSE;
		return p3 == 0 || building_faction == p3;
	}
	return building_type == p2;
}

gboolean
lf_quest_sites_is_residence(gint building_type)
{
	return building_type >= (gint)LF_BUILDING_TYPE_HOUSE1 &&
	       building_type <= (gint)LF_BUILDING_TYPE_HOUSE4;
}

gboolean
lf_quest_sites_is_dungeon_location(LfLocationType location_type)
{
	return location_type == LF_LOCATION_TYPE_DUNGEON_KEEP ||
	       location_type == LF_LOCATION_TYPE_DUNGEON_LABYRINTH ||
	       location_type == LF_LOCATION_TYPE_DUNGEON_RUIN ||
	       location_type == LF_LOCATION_TYPE_GRAVEYARD;
}

gboolean
lf_quest_sites_dungeon_matches(
	const LfLocationSummary *summary,
	gint                     dungeon_type
){
	gint type;

	g_return_val_if_fail(summary != NULL, FALSE);

	if (!lf_quest_sites_is_dungeon_location(summary->location_type))
		return FALSE;
	type = (gint)summary->dungeon_type;
	if (dungeon_type == -1)
		return type >= 0 && type <= 16;
	return type == dungeon_type;
}

/* RMBLayout.IsNamedBuilding: shops, banks, libraries, halls, temples, taverns, palaces */
static gboolean
is_named_building(gint building_type)
{
	switch (building_type) {
	case LF_BUILDING_TYPE_ALCHEMIST:
	case LF_BUILDING_TYPE_ARMORER:
	case LF_BUILDING_TYPE_BANK:
	case LF_BUILDING_TYPE_BOOKSELLER:
	case LF_BUILDING_TYPE_CLOTHING_STORE:
	case LF_BUILDING_TYPE_FURNITURE_STORE:
	case LF_BUILDING_TYPE_GEM_STORE:
	case LF_BUILDING_TYPE_GENERAL_STORE:
	case LF_BUILDING_TYPE_LIBRARY:
	case LF_BUILDING_TYPE_GUILD_HALL:
	case LF_BUILDING_TYPE_PAWN_SHOP:
	case LF_BUILDING_TYPE_WEAPON_SMITH:
	case LF_BUILDING_TYPE_TEMPLE:
	case LF_BUILDING_TYPE_TAVERN:
	case LF_BUILDING_TYPE_PALACE:
		return TRUE;
	default:
		return FALSE;
	}
}

/* the decoded RMB block of a location block name, or NULL */
static LfRmbBlock *
open_rmb(
	LfBlocksFile *blocks,
	const gchar  *name
){
	g_autoptr(GError) error = NULL;
	const gchar *resolved;
	guint index;
	LfRmbBlock *block;

	if (name == NULL)
		return NULL;
	resolved = lf_blocks_file_check_name(blocks, name);
	if (resolved == NULL || !lf_blocks_file_find_block(blocks, resolved, &index))
		return NULL;
	block = lf_blocks_file_get_rmb(blocks, index, &error);
	if (block == NULL)
		g_debug("quest sites: block %s: %s", resolved, error->message);
	return block;
}

/*
 * building_markers:
 * EnumerateBuildingQuestMarkers: the interior's 199.11 (spawn) and
 * 199.18 (item) flats at the interior builder's engine position of
 * their base (x, -y, -z) * scale, where a person's feet go.
 */
static void
building_markers(
	LfRmbBlock          *block,
	guint                record,
	LfQuestSiteBuilding *building
){
	const LfRmbFlatRecord *flats;
	guint n;
	guint i;

	flats = lf_rmb_block_get_flats(block, record, LF_RMB_BLOCK_PART_INTERIOR, &n);
	for (i = 0; flats != NULL && i < n; i++) {
		LfQuestMarker marker;

		if (flats[i].texture_archive != LF_QUEST_SITES_EDITOR_ARCHIVE)
			continue;
		marker.position[0] = (gfloat)flats[i].x_pos * LF_WORLD_SCALE;
		marker.position[1] = -(gfloat)flats[i].y_pos * LF_WORLD_SCALE;
		marker.position[2] = -(gfloat)flats[i].z_pos * LF_WORLD_SCALE;
		if (flats[i].texture_record == LF_QUEST_SITES_SPAWN_MARKER)
			g_array_append_val(building->spawn_markers, marker);
		else if (flats[i].texture_record == LF_QUEST_SITES_ITEM_MARKER)
			g_array_append_val(building->item_markers, marker);
	}
}

/*
 * lf_quest_sites_collect_buildings:
 * GetLocationBuildingData: named buildings (shops, halls, taverns ...)
 * take the next unused MAPS.BSA record of the same type for their name
 * seed, faction and quality, in block order; other buildings keep the
 * RMB block's own data.
 */
GPtrArray *
lf_quest_sites_collect_buildings(
	LfLocation   *location,
	LfBlocksFile *blocks
){
	GPtrArray *out;
	const LfLocationBuilding *pool;
	g_autofree gboolean *used = NULL;
	guint n_pool;
	guint width;
	guint height;
	guint x;
	guint y;

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_site_building_free);
	g_return_val_if_fail(location != NULL, out);
	g_return_val_if_fail(LF_IS_BLOCKS_FILE(blocks), out);

	pool = lf_location_get_buildings(location, &n_pool);
	used = g_new0(gboolean, MAX(n_pool, 1u));
	width = lf_location_get_width(location);
	height = lf_location_get_height(location);
	for (y = 0; y < height; y++) {
		for (x = 0; x < width; x++) {
			g_autoptr(LfRmbBlock) block = NULL;
			const LfRmbBuildingData *data;
			guint n_data;
			guint n_records;
			guint i;

			block = open_rmb(blocks, lf_location_get_block_name(location, x, y));
			if (block == NULL)
				continue;
			data = lf_rmb_block_get_building_data(block, &n_data);
			(void)lf_rmb_block_get_subrecords(block, &n_records);
			for (i = 0; i < n_records && i < n_data; i++) {
				LfQuestSiteBuilding *building;
				guint p;

				building = lf_quest_site_building_new(x, y, i, (gint)data[i].building_type);
				building->faction_id = (gint)data[i].faction_id;
				building->quality = (gint)data[i].quality;
				building->name_seed = (guint)data[i].name_seed;
				if (is_named_building(building->building_type)) {
					for (p = 0; p < n_pool; p++) {
						if (used[p] || (gint)pool[p].building_type != building->building_type)
							continue;
						used[p] = TRUE;
						building->name_seed = (guint)pool[p].name_seed;
						building->faction_id = (gint)pool[p].faction_id;
						building->quality = (gint)pool[p].quality;
						break;
					}
				}
				building_markers(block, i, building);
				g_ptr_array_add(out, building);
			}
		}
	}
	return out;
}

/*
 * lf_quest_sites_collect_dungeon_markers:
 * DaggerfallDungeon.LayoutDungeon puts block (X, Z) at (X, 0, Z) *
 * RDBSide; a flat's engine position is that origin plus its record
 * position (x, -y, z) * scale, with Z negated into engine space (the
 * dungeon builder's point_position).
 */
gboolean
lf_quest_sites_collect_dungeon_markers(
	LfLocation   *location,
	LfBlocksFile *blocks,
	GArray       *spawn_markers,
	GArray       *item_markers
){
	const LfDungeonBlock *list;
	guint n;
	guint b;

	g_return_val_if_fail(location != NULL, FALSE);
	g_return_val_if_fail(LF_IS_BLOCKS_FILE(blocks), FALSE);

	if (!lf_location_has_dungeon(location))
		return FALSE;
	list = lf_location_get_dungeon_blocks(location, &n);
	for (b = 0; b < n; b++) {
		g_autoptr(LfRdbBlock) block = NULL;
		g_autoptr(GError) error = NULL;
		guint index;
		guint root;

		if (!lf_blocks_file_find_block(blocks, list[b].block_name, &index))
			continue;
		block = lf_blocks_file_get_rdb(blocks, index, &error);
		if (block == NULL)
			continue;
		for (root = 0; root < lf_rdb_block_get_root_count(block); root++) {
			const LfRdbObject *objects;
			guint count;
			guint i;

			objects = lf_rdb_block_get_objects(block, root, &count);
			for (i = 0; objects != NULL && i < count; i++) {
				const LfRdbFlatResource *flat;
				LfQuestMarker marker;
				gfloat origin_x;
				gfloat origin_z;

				if (objects[i].type != LF_RDB_RESOURCE_TYPE_FLAT)
					continue;
				flat = &objects[i].resources.flat_resource;
				if (flat->texture_archive != LF_QUEST_SITES_EDITOR_ARCHIVE ||
				    (flat->texture_record != LF_QUEST_SITES_SPAWN_MARKER &&
				     flat->texture_record != LF_QUEST_SITES_ITEM_MARKER))
					continue;
				origin_x = (gfloat)(list[b].x * RDB_SIDE_UNITS) * LF_WORLD_SCALE;
				origin_z = (gfloat)(list[b].z * RDB_SIDE_UNITS) * LF_WORLD_SCALE;
				marker.position[0] = origin_x + (gfloat)objects[i].x_pos * LF_WORLD_SCALE;
				marker.position[1] = -(gfloat)objects[i].y_pos * LF_WORLD_SCALE;
				marker.position[2] = -(origin_z + (gfloat)objects[i].z_pos * LF_WORLD_SCALE);
				if (flat->texture_record == LF_QUEST_SITES_SPAWN_MARKER) {
					if (spawn_markers != NULL)
						g_array_append_val(spawn_markers, marker);
				} else if (item_markers != NULL) {
					g_array_append_val(item_markers, marker);
				}
			}
		}
	}
	return TRUE;
}
