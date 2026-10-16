/*
 * lf-quest-sites-private.h - where quest places, persons, items and foes go
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not scanned.  The site selection of Daggerfall
 * Unity's Place resource (Questing/Place.cs: CollectQuestSitesOfBuildingType,
 * SelectRemoteTownSite, SelectRemoteDungeonSite,
 * SelectRemoteLocationExteriorSite, SetupFixedLocation, the quest
 * markers of EnumerateBuildingQuestMarkers and
 * EnumerateDungeonQuestMarkers, IsPlayerAtBuildingType and
 * IsPlayerAtDungeonType; MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop) as plain functions over the map and block readers, used by
 * #LfQuestSessionWorld (lf-quest-session-world.c).  Tests include this
 * header (after librefall.h) to check the collectors on synthetic blocks.
 * See docs/quests/world.org.
 */

#ifndef LF_QUEST_SITES_PRIVATE_H
#define LF_QUEST_SITES_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* TEXTURE.199 editor flats Daggerfall places quest resources at */
#define LF_QUEST_SITES_SPAWN_MARKER (11)
#define LF_QUEST_SITES_ITEM_MARKER  (18)

/* Place.cs' wildcard building types for "p2 = -1" (p3 picks the set) */
#define LF_QUEST_SITES_ANY_VALID (-1)
#define LF_QUEST_SITES_ANY_HOUSE (-2)
#define LF_QUEST_SITES_ANY_SHOP  (-3)

/* one quest marker: an engine position of the space it belongs to */
typedef struct {
	gfloat position[3];
} LfQuestMarker;

/*
 * LfQuestSiteBuilding:
 * One building of a location as a quest site candidate: its key (packed
 * like lf_building_directory_make_key()), block and record, the merged
 * building data (type, faction, quality, name seed: named buildings take
 * the location's MAPS.BSA record, as RMBLayout.GetLocationBuildingData
 * does) and the quest markers of its interior (feet positions in the
 * interior scene's engine space).
 */
typedef struct {
	gint      key;
	guint     block_x;
	guint     block_y;
	guint     record;
	gint      building_type;
	gint      faction_id;
	gint      quality;
	guint     name_seed;
	GArray   *spawn_markers;   /* LfQuestMarker */
	GArray   *item_markers;    /* LfQuestMarker */
} LfQuestSiteBuilding;

/* a building with empty marker lists */
LfQuestSiteBuilding *
lf_quest_site_building_new(
	guint block_x,
	guint block_y,
	guint record,
	gint  building_type
);

void
lf_quest_site_building_free(LfQuestSiteBuilding *building);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQuestSiteBuilding, lf_quest_site_building_free)

/* TRUE when the building has a spawn or an item marker (ValidateQuestMarkers) */
gboolean
lf_quest_site_building_has_markers(const LfQuestSiteBuilding *building);

/*
 * lf_quest_sites_collect_buildings:
 * Every building of @location's RMB grid (GetLocationBuildingData and
 * GetBuildingData, plus EnumerateBuildingQuestMarkers).  Blocks the BSA
 * lacks are skipped.
 * Returns: (transfer full) (element-type LfQuestSiteBuilding): never NULL
 */
GPtrArray *
lf_quest_sites_collect_buildings(
	LfLocation   *location,
	LfBlocksFile *blocks
);

/*
 * lf_quest_sites_collect_dungeon_markers:
 * The quest markers of every block of @location's dungeon
 * (EnumerateDungeonQuestMarkers) at their dungeon scene positions.
 * Returns: FALSE when the location has no dungeon
 */
gboolean
lf_quest_sites_collect_dungeon_markers(
	LfLocation   *location,
	LfBlocksFile *blocks,
	GArray       *spawn_markers,
	GArray       *item_markers
);

/*
 * lf_quest_sites_type_matches:
 * CollectQuestSitesOfBuildingType's type test: @wanted is a building
 * type or one of the LF_QUEST_SITES_ANY_* wildcards.
 */
gboolean
lf_quest_sites_type_matches(
	gint building_type,
	gint wanted
);

/*
 * lf_quest_sites_wanted_type:
 * The building type (or wildcard) a building place asks for: p2, or the
 * wildcard p3 selects when p2 is -1 (0 any valid, 1 a house, 2 a shop).
 */
gint
lf_quest_sites_wanted_type(
	gint p2,
	gint p3
);

/* IsPlayerAtBuildingType: the building the player is in matches p2/p3 */
gboolean
lf_quest_sites_player_at_building_type(
	gint building_type,
	gint building_faction,
	gint p2,
	gint p3
);

/* RMBLayout.IsResidence (House1 .. House4) */
gboolean
lf_quest_sites_is_residence(gint building_type);

/* Place.IsDungeonType: keeps, labyrinths, ruins and graveyards */
gboolean
lf_quest_sites_is_dungeon_location(LfLocationType location_type);

/*
 * lf_quest_sites_dungeon_matches:
 * CollectDungeonIndicesOfType: a location of a dungeon location type
 * whose dungeon type is @dungeon_type (0 .. 16), or any of 0 .. 16
 * when @dungeon_type is -1.
 */
gboolean
lf_quest_sites_dungeon_matches(
	const LfLocationSummary *summary,
	gint                     dungeon_type
);

/* the editor-flat archive of the dungeon and interior markers */
#define LF_QUEST_SITES_EDITOR_ARCHIVE (199)

G_END_DECLS

#endif /* LF_QUEST_SITES_PRIVATE_H */
