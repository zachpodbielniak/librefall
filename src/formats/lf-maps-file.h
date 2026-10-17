/*
 * lf-maps-file.h - MAPS.BSA region and location reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MAPS_FILE_H
#define LF_MAPS_FILE_H

#include <gio/gio.h>
#include "lf-types.h"
#include "formats/lf-bsa-file.h"
#include "formats/lf-pak-file.h"

G_BEGIN_DECLS

/**
 * LF_MAPS_REGION_COUNT:
 *
 * Number of regions in the shipped MAPS.BSA and in the built-in region
 * name table.
 */
#define LF_MAPS_REGION_COUNT (62)

/**
 * LF_LOCATION_MAX_BLOCKS:
 *
 * Capacity of a location's exterior block grid (at most 8 x 8 blocks).
 */
#define LF_LOCATION_MAX_BLOCKS (64)

/**
 * LfLocationType:
 * @LF_LOCATION_TYPE_TOWN_CITY: large settlement
 * @LF_LOCATION_TYPE_TOWN_HAMLET: medium settlement
 * @LF_LOCATION_TYPE_TOWN_VILLAGE: small settlement
 * @LF_LOCATION_TYPE_HOME_FARMS: farmhouse
 * @LF_LOCATION_TYPE_DUNGEON_LABYRINTH: large dungeon
 * @LF_LOCATION_TYPE_RELIGION_TEMPLE: temple
 * @LF_LOCATION_TYPE_TAVERN: tavern
 * @LF_LOCATION_TYPE_DUNGEON_KEEP: medium dungeon
 * @LF_LOCATION_TYPE_HOME_WEALTHY: wealthy home
 * @LF_LOCATION_TYPE_RELIGION_CULT: cult
 * @LF_LOCATION_TYPE_DUNGEON_RUIN: small dungeon
 * @LF_LOCATION_TYPE_HOME_POOR: poor home
 * @LF_LOCATION_TYPE_GRAVEYARD: graveyard
 * @LF_LOCATION_TYPE_COVEN: coven
 * @LF_LOCATION_TYPE_HOME_YOUR_SHIPS: the player's ship
 * @LF_LOCATION_TYPE_NONE: no location type
 *
 * Automap location types (DFRegion.LocationTypes).  The map table
 * stores a 5-bit field, so unnamed values 15-31 are passed through
 * verbatim.
 */
typedef enum {
	LF_LOCATION_TYPE_TOWN_CITY = 0,
	LF_LOCATION_TYPE_TOWN_HAMLET = 1,
	LF_LOCATION_TYPE_TOWN_VILLAGE = 2,
	LF_LOCATION_TYPE_HOME_FARMS = 3,
	LF_LOCATION_TYPE_DUNGEON_LABYRINTH = 4,
	LF_LOCATION_TYPE_RELIGION_TEMPLE = 5,
	LF_LOCATION_TYPE_TAVERN = 6,
	LF_LOCATION_TYPE_DUNGEON_KEEP = 7,
	LF_LOCATION_TYPE_HOME_WEALTHY = 8,
	LF_LOCATION_TYPE_RELIGION_CULT = 9,
	LF_LOCATION_TYPE_DUNGEON_RUIN = 10,
	LF_LOCATION_TYPE_HOME_POOR = 11,
	LF_LOCATION_TYPE_GRAVEYARD = 12,
	LF_LOCATION_TYPE_COVEN = 13,
	LF_LOCATION_TYPE_HOME_YOUR_SHIPS = 14,
	LF_LOCATION_TYPE_NONE = 0xffff
} LfLocationType;

GType lf_location_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LOCATION_TYPE (lf_location_type_get_type())

/**
 * LfDungeonType:
 * @LF_DUNGEON_TYPE_CRYPT: crypt
 * @LF_DUNGEON_TYPE_ORC_STRONGHOLD: orc stronghold
 * @LF_DUNGEON_TYPE_HUMAN_STRONGHOLD: human stronghold
 * @LF_DUNGEON_TYPE_PRISON: prison
 * @LF_DUNGEON_TYPE_DESECRATED_TEMPLE: desecrated temple
 * @LF_DUNGEON_TYPE_MINE: mine
 * @LF_DUNGEON_TYPE_NATURAL_CAVE: natural cave
 * @LF_DUNGEON_TYPE_COVEN: coven
 * @LF_DUNGEON_TYPE_VAMPIRE_HAUNT: vampire haunt
 * @LF_DUNGEON_TYPE_LABORATORY: laboratory
 * @LF_DUNGEON_TYPE_HARPY_NEST: harpy nest
 * @LF_DUNGEON_TYPE_RUINED_CASTLE: ruined castle
 * @LF_DUNGEON_TYPE_SPIDER_NEST: spider nest
 * @LF_DUNGEON_TYPE_GIANT_STRONGHOLD: giant stronghold
 * @LF_DUNGEON_TYPE_DRAGONS_DEN: dragon's den
 * @LF_DUNGEON_TYPE_BARBARIAN_STRONGHOLD: barbarian stronghold
 * @LF_DUNGEON_TYPE_VOLCANIC_CAVES: volcanic caves
 * @LF_DUNGEON_TYPE_SCORPION_NEST: scorpion nest
 * @LF_DUNGEON_TYPE_CEMETERY: cemetery
 * @LF_DUNGEON_TYPE_NO_DUNGEON: the location has no dungeon
 *
 * Dungeon types from the map table (DFRegion.DungeonTypes, named after
 * the Daggerfall Chronicles).  The field is a raw byte; unnamed values
 * are passed through verbatim.
 */
typedef enum {
	LF_DUNGEON_TYPE_CRYPT = 0,
	LF_DUNGEON_TYPE_ORC_STRONGHOLD = 1,
	LF_DUNGEON_TYPE_HUMAN_STRONGHOLD = 2,
	LF_DUNGEON_TYPE_PRISON = 3,
	LF_DUNGEON_TYPE_DESECRATED_TEMPLE = 4,
	LF_DUNGEON_TYPE_MINE = 5,
	LF_DUNGEON_TYPE_NATURAL_CAVE = 6,
	LF_DUNGEON_TYPE_COVEN = 7,
	LF_DUNGEON_TYPE_VAMPIRE_HAUNT = 8,
	LF_DUNGEON_TYPE_LABORATORY = 9,
	LF_DUNGEON_TYPE_HARPY_NEST = 10,
	LF_DUNGEON_TYPE_RUINED_CASTLE = 11,
	LF_DUNGEON_TYPE_SPIDER_NEST = 12,
	LF_DUNGEON_TYPE_GIANT_STRONGHOLD = 13,
	LF_DUNGEON_TYPE_DRAGONS_DEN = 14,
	LF_DUNGEON_TYPE_BARBARIAN_STRONGHOLD = 15,
	LF_DUNGEON_TYPE_VOLCANIC_CAVES = 16,
	LF_DUNGEON_TYPE_SCORPION_NEST = 17,
	LF_DUNGEON_TYPE_CEMETERY = 18,
	LF_DUNGEON_TYPE_NO_DUNGEON = 255
} LfDungeonType;

GType lf_dungeon_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_DUNGEON_TYPE (lf_dungeon_type_get_type())

/**
 * LfClimate:
 * @LF_CLIMATE_OCEAN: ocean
 * @LF_CLIMATE_DESERT: desert
 * @LF_CLIMATE_DESERT2: hot desert (seen in Dak'fron)
 * @LF_CLIMATE_MOUNTAIN: mountain
 * @LF_CLIMATE_RAINFOREST: rainforest
 * @LF_CLIMATE_SWAMP: swamp
 * @LF_CLIMATE_SUBTROPICAL: subtropical
 * @LF_CLIMATE_MOUNTAIN_WOODS: mountain woods
 * @LF_CLIMATE_WOODLANDS: woodlands (the default climate)
 * @LF_CLIMATE_HAUNTED_WOODLANDS: haunted woodlands
 *
 * World climate values stored in CLIMATE.PAK (MapsFile.Climates).
 */
typedef enum {
	LF_CLIMATE_OCEAN = 223,
	LF_CLIMATE_DESERT = 224,
	LF_CLIMATE_DESERT2 = 225,
	LF_CLIMATE_MOUNTAIN = 226,
	LF_CLIMATE_RAINFOREST = 227,
	LF_CLIMATE_SWAMP = 228,
	LF_CLIMATE_SUBTROPICAL = 229,
	LF_CLIMATE_MOUNTAIN_WOODS = 230,
	LF_CLIMATE_WOODLANDS = 231,
	LF_CLIMATE_HAUNTED_WOODLANDS = 232
} LfClimate;

GType lf_climate_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CLIMATE (lf_climate_get_type())

/**
 * LF_CLIMATE_DEFAULT:
 *
 * MapsFile.DefaultClimate.
 */
#define LF_CLIMATE_DEFAULT (LF_CLIMATE_WOODLANDS)

/**
 * LfClimateBaseType:
 * @LF_CLIMATE_BASE_TYPE_NONE: none
 * @LF_CLIMATE_BASE_TYPE_DESERT: desert textures (archive offset 0)
 * @LF_CLIMATE_BASE_TYPE_MOUNTAIN: mountain textures (offset 100)
 * @LF_CLIMATE_BASE_TYPE_TEMPERATE: temperate textures (offset 300)
 * @LF_CLIMATE_BASE_TYPE_SWAMP: swamp textures (offset 400)
 *
 * Texture climate families (DFLocation.ClimateBaseType); the values
 * are the texture archive offsets.
 */
typedef enum {
	LF_CLIMATE_BASE_TYPE_NONE = -1,
	LF_CLIMATE_BASE_TYPE_DESERT = 0,
	LF_CLIMATE_BASE_TYPE_MOUNTAIN = 100,
	LF_CLIMATE_BASE_TYPE_TEMPERATE = 300,
	LF_CLIMATE_BASE_TYPE_SWAMP = 400
} LfClimateBaseType;

GType lf_climate_base_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CLIMATE_BASE_TYPE (lf_climate_base_type_get_type())

/**
 * LfClimateSettings:
 * @world_climate: the CLIMATE.PAK value the settings were derived from
 * @climate_type: the texture climate family
 * @ground_archive: terrain texture archive (2, 102, 302 or 402)
 * @nature_archive: nature billboard archive (500-511,
 *   DFLocation.ClimateTextureSet)
 * @sky_base: first sky set index (0, 8, 16 or 24)
 * @people: faction race of the inhabitants (FactionFile.FactionRaces:
 *   0 Nord, 2 Redguard, 3 Breton)
 *
 * MapsFile.GetWorldClimateSettings.  Daggerfall Unity also has a
 * NatureSet field, which always equals @nature_archive.
 */
typedef struct {
	gint              world_climate;
	LfClimateBaseType climate_type;
	gint              ground_archive;
	gint              nature_archive;
	gint              sky_base;
	gint              people;
} LfClimateSettings;

/**
 * LfLocationSummary:
 * @name: (not nullable): the location name from MAPNAMES (at most 32
 *   bytes)
 * @map_id: map id; the low 20 bits are the map pixel id
 * @latitude: latitude (17-bit field)
 * @longitude: longitude (16-bit field)
 * @location_type: automap type (5-bit field)
 * @dungeon_type: dungeon type byte
 * @discovered: the "discovered" flag (bit 30 of the bitfield)
 * @key: a key for the contents of the location
 * @map_pixel_x: map pixel X derived from @longitude
 * @map_pixel_y: map pixel Y derived from @latitude
 *
 * One 17-byte MAPTABLE record plus its name (DFRegion.RegionMapTable).
 */
typedef struct {
	const gchar    *name;
	gint32          map_id;
	gint32          latitude;
	gint32          longitude;
	LfLocationType  location_type;
	LfDungeonType   dungeon_type;
	gboolean        discovered;
	guint32         key;
	gint            map_pixel_x;
	gint            map_pixel_y;
} LfLocationSummary;

/**
 * LfLocationRecordHeader:
 * @x: X position in world units
 * @y: Y (north) position in world units
 * @is_exterior: 0x8000 for exterior records
 * @unknown1: unknown
 * @unknown2: unknown
 * @location_id: id linking an exterior to its dungeon and to quests
 * @is_interior: 1 for dungeon records
 * @exterior_location_id: for dungeons, the exterior location id
 * @location_name: (not nullable): the name stored in the record
 *
 * The shared header of exterior (MAPPITEM) and dungeon (MAPDITEM)
 * records (DFLocation.LocationRecordElementHeader).  Fields that are
 * constant or always zero in the shipped data are not exposed.
 */
typedef struct {
	gint32       x;
	gint32       y;
	guint16      is_exterior;
	guint32      unknown1;
	guint32      unknown2;
	guint16      location_id;
	guint16      is_interior;
	guint32      exterior_location_id;
	const gchar *location_name;
} LfLocationRecordHeader;

/**
 * LfLocationDoor:
 * @building_data_index: index into the location's buildings
 * @null_value: always zero
 * @mask: unknown mask
 * @unknown1: unknown
 * @unknown2: unknown
 *
 * A 6-byte door element (DFLocation.LocationDoorElement).
 */
typedef struct {
	guint16 building_data_index;
	guint8  null_value;
	guint8  mask;
	guint8  unknown1;
	guint8  unknown2;
} LfLocationDoor;

/**
 * LfLocationBuilding:
 * @name_seed: seed for the building's generated name
 * @service_time_limit: service time limit
 * @unknown: unknown
 * @unknown2: unknown
 * @unknown3: unknown
 * @unknown4: unknown
 * @faction_id: owning faction
 * @sector: sector
 * @location_id: location id
 * @building_type: DFLocation.BuildingTypes value (0x00-0x18, or
 *   0x74/0xdf/0xf9/0xfa for the specials)
 * @quality: quality 1-20
 *
 * A 26-byte building record (DFLocation.BuildingData).
 */
typedef struct {
	guint16 name_seed;
	guint32 service_time_limit;
	guint16 unknown;
	guint16 unknown2;
	guint32 unknown3;
	guint32 unknown4;
	guint16 faction_id;
	gint16  sector;
	guint16 location_id;
	guint8  building_type;
	guint8  quality;
} LfLocationBuilding;

/**
 * LfDungeonBlock:
 * @x: block X in the dungeon grid
 * @z: block Z in the dungeon grid
 * @block_number: RDB block number (10 bits)
 * @is_starting_block: the player enters in this block
 * @block_index: index into the RDB letter table "NWLSBM"
 * @block_name: (not nullable): e.g. "W0000005.RDB"
 *
 * One dungeon layout entry (DFLocation.DungeonBlock).
 */
typedef struct {
	gint8        x;
	gint8        z;
	guint16      block_number;
	gboolean     is_starting_block;
	guint8       block_index;
	const gchar *block_name;
} LfDungeonBlock;

/* ------------------------------------------------------------------ */

#define LF_TYPE_REGION (lf_region_get_type())

/**
 * LfRegion:
 *
 * A decoded region: its name and the MAPNAMES + MAPTABLE summary of
 * every location (DFRegion).  Reference-counted and immutable.
 */
typedef struct _LfRegion LfRegion;

GType
lf_region_get_type(void) G_GNUC_CONST;

/**
 * lf_region_ref:
 * @self: an #LfRegion
 *
 * Returns: (transfer full): @self
 */
LfRegion *
lf_region_ref(LfRegion *self);

/**
 * lf_region_unref:
 * @self: an #LfRegion
 */
void
lf_region_unref(LfRegion *self);

/**
 * lf_region_get_index:
 * @self: an #LfRegion
 *
 * Returns: the region index
 */
guint
lf_region_get_index(LfRegion *self);

/**
 * lf_region_get_name:
 * @self: an #LfRegion
 *
 * Returns: (transfer none): the canonical (not localized) region name
 */
const gchar *
lf_region_get_name(LfRegion *self);

/**
 * lf_region_get_location_count:
 * @self: an #LfRegion
 *
 * Returns: the number of locations (0 for the unpopulated regions)
 */
guint
lf_region_get_location_count(LfRegion *self);

/**
 * lf_region_get_locations:
 * @self: an #LfRegion
 * @n_locations: (out): the number of locations
 *
 * Returns: (transfer none) (array length=n_locations): every location
 *   summary in file order
 */
const LfLocationSummary *
lf_region_get_locations(
	LfRegion *self,
	guint    *n_locations
);

/**
 * lf_region_get_location:
 * @self: an #LfRegion
 * @index: a location index
 *
 * Returns: (transfer none) (nullable): the summary, or %NULL when
 *   @index is out of range
 */
const LfLocationSummary *
lf_region_get_location(
	LfRegion *self,
	guint     index
);

/**
 * lf_region_find_location:
 * @self: an #LfRegion
 * @name: a location name, compared without regard to ASCII case
 * @out_index: (out) (optional): the location index
 *
 * Some names occur more than once in a region; the first one wins, as
 * in DFRegion.MapNameLookup.
 *
 * Returns: %TRUE when found
 */
gboolean
lf_region_find_location(
	LfRegion    *self,
	const gchar *name,
	guint       *out_index
);

/**
 * lf_region_find_location_by_map_id:
 * @self: an #LfRegion
 * @map_id: a full map id
 * @out_index: (out) (optional): the location index
 *
 * DFRegion.MapIdLookup: the first location with @map_id.
 *
 * Returns: %TRUE when found
 */
gboolean
lf_region_find_location_by_map_id(
	LfRegion *self,
	gint32    map_id,
	guint    *out_index
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfRegion, lf_region_unref)

/* ------------------------------------------------------------------ */

#define LF_TYPE_LOCATION (lf_location_get_type())

/**
 * LfLocation:
 *
 * A fully decoded location (DFLocation): its map table summary, the
 * exterior record from MAPPITEM (doors, buildings, block grid) and, when
 * present, the dungeon record from MAPDITEM.  Reference-counted and
 * immutable.
 */
typedef struct _LfLocation LfLocation;

GType
lf_location_get_type(void) G_GNUC_CONST;

/**
 * lf_location_ref:
 * @self: an #LfLocation
 *
 * Returns: (transfer full): @self
 */
LfLocation *
lf_location_ref(LfLocation *self);

/**
 * lf_location_unref:
 * @self: an #LfLocation
 */
void
lf_location_unref(LfLocation *self);

/**
 * lf_location_get_name:
 * @self: an #LfLocation
 *
 * Returns: (transfer none): the name from MAPNAMES
 */
const gchar *
lf_location_get_name(LfLocation *self);

/**
 * lf_location_get_region_name:
 * @self: an #LfLocation
 *
 * Returns: (transfer none): the canonical region name
 */
const gchar *
lf_location_get_region_name(LfLocation *self);

/**
 * lf_location_get_region_index:
 * @self: an #LfLocation
 *
 * Returns: the region index
 */
guint
lf_location_get_region_index(LfLocation *self);

/**
 * lf_location_get_location_index:
 * @self: an #LfLocation
 *
 * Returns: the location index inside the region
 */
guint
lf_location_get_location_index(LfLocation *self);

/**
 * lf_location_get_summary:
 * @self: an #LfLocation
 *
 * Returns: (transfer none): the map table data (DFLocation.MapTableData)
 */
const LfLocationSummary *
lf_location_get_summary(LfLocation *self);

/**
 * lf_location_get_exterior_header:
 * @self: an #LfLocation
 *
 * Returns: (transfer none): the exterior record header
 */
const LfLocationRecordHeader *
lf_location_get_exterior_header(LfLocation *self);

/**
 * lf_location_get_exterior_doors:
 * @self: an #LfLocation
 * @n_doors: (out): the number of doors
 *
 * Returns: (transfer none) (array length=n_doors): exterior doors
 */
const LfLocationDoor *
lf_location_get_exterior_doors(
	LfLocation *self,
	guint      *n_doors
);

/**
 * lf_location_get_buildings:
 * @self: an #LfLocation
 * @n_buildings: (out): the number of buildings
 *
 * Returns: (transfer none) (array length=n_buildings): the building list
 */
const LfLocationBuilding *
lf_location_get_buildings(
	LfLocation *self,
	guint      *n_buildings
);

/**
 * lf_location_get_another_name:
 * @self: an #LfLocation
 *
 * Returns: (transfer none): ExteriorData.AnotherName
 */
const gchar *
lf_location_get_another_name(LfLocation *self);

/**
 * lf_location_get_exterior_map_id:
 * @self: an #LfLocation
 *
 * Returns: ExteriorData.MapId
 */
gint32
lf_location_get_exterior_map_id(LfLocation *self);

/**
 * lf_location_get_exterior_location_id:
 * @self: an #LfLocation
 *
 * Returns: ExteriorData.LocationId
 */
guint32
lf_location_get_exterior_location_id(LfLocation *self);

/**
 * lf_location_get_width:
 * @self: an #LfLocation
 *
 * Returns: exterior width in RMB blocks
 */
guint
lf_location_get_width(LfLocation *self);

/**
 * lf_location_get_height:
 * @self: an #LfLocation
 *
 * Returns: exterior height in RMB blocks
 */
guint
lf_location_get_height(LfLocation *self);

/**
 * lf_location_get_port_town_and_unknown:
 * @self: an #LfLocation
 *
 * Returns: ExteriorData.PortTownAndUnknown; non-zero for port towns
 */
guint8
lf_location_get_port_town_and_unknown(LfLocation *self);

/**
 * lf_location_is_port_town:
 * @self: an #LfLocation
 *
 * Returns: %TRUE when PortTownAndUnknown is non-zero (the test the
 *   banking window uses for ship sales)
 */
gboolean
lf_location_is_port_town(LfLocation *self);

/**
 * lf_location_get_letter1:
 * @self: an #LfLocation
 *
 * Returns: ExteriorData.Letter1ForRMBName, the character code used as
 *   the first block name letter when a block's character has bit 0x10
 */
guint8
lf_location_get_letter1(LfLocation *self);

/**
 * lf_location_get_block_names:
 * @self: an #LfLocation
 * @n_names: (out): width * height
 *
 * Returns: (transfer none) (array length=n_names) (element-type utf8):
 *   the exterior RMB block names, row-major; name (x, y) is at
 *   y * width + x
 */
const gchar * const *
lf_location_get_block_names(
	LfLocation *self,
	guint      *n_names
);

/**
 * lf_location_get_block_name:
 * @self: an #LfLocation
 * @x: block X
 * @y: block Y
 *
 * MapsFile.GetRmbBlockName.
 *
 * Returns: (transfer none) (nullable): the RMB name, or %NULL outside
 *   the grid
 */
const gchar *
lf_location_get_block_name(
	LfLocation *self,
	guint       x,
	guint       y
);

/**
 * lf_location_get_block_raw:
 * @self: an #LfLocation
 * @x: block X
 * @y: block Y
 * @block_index: (out) (optional): index into the RMB prefix table
 * @block_number: (out) (optional): block number
 * @block_character: (out) (optional): letter/temple bits
 *
 * The three raw bytes a block name is resolved from.
 *
 * Returns: %TRUE when (@x, @y) is inside the grid
 */
gboolean
lf_location_get_block_raw(
	LfLocation *self,
	guint       x,
	guint       y,
	guint8     *block_index,
	guint8     *block_number,
	guint8     *block_character
);

/**
 * lf_location_has_custom_position:
 * @self: an #LfLocation
 *
 * DFLocation.HasCustomLocationPosition: a 1 x 1 location whose only
 * block name starts with "CUST".
 *
 * Returns: %TRUE for custom-positioned locations
 */
gboolean
lf_location_has_custom_position(LfLocation *self);

/**
 * lf_location_has_dungeon:
 * @self: an #LfLocation
 *
 * Returns: %TRUE when MAPDITEM holds a dungeon for this location
 */
gboolean
lf_location_has_dungeon(LfLocation *self);

/**
 * lf_location_get_dungeon_header:
 * @self: an #LfLocation
 *
 * Returns: (transfer none) (nullable): the dungeon record header, or
 *   %NULL without a dungeon
 */
const LfLocationRecordHeader *
lf_location_get_dungeon_header(LfLocation *self);

/**
 * lf_location_get_dungeon_blocks:
 * @self: an #LfLocation
 * @n_blocks: (out): the number of blocks (0 without a dungeon)
 *
 * The dungeon layout as stored (Daggerfall Unity's optional "smaller
 * dungeons" rewrite is a game-layer decision and is not applied).
 *
 * Returns: (transfer none) (array length=n_blocks) (nullable): the
 *   dungeon blocks
 */
const LfDungeonBlock *
lf_location_get_dungeon_blocks(
	LfLocation *self,
	guint      *n_blocks
);

/**
 * lf_location_get_climate_index:
 * @self: an #LfLocation
 *
 * The CLIMATE.PAK value at the location's map pixel, sampled WITHOUT
 * the +1 column shift lf_maps_file_get_climate_index() applies (as in
 * MapsFile.ReadClimatePoliticData).
 *
 * Returns: the climate value, or -1 when no CLIMATE.PAK was loaded
 */
gint
lf_location_get_climate_index(LfLocation *self);

/**
 * lf_location_get_politic_index:
 * @self: an #LfLocation
 *
 * The POLITIC.PAK value at the location's map pixel (unshifted, like
 * lf_location_get_climate_index()); region index + 128 on real data.
 *
 * Returns: the politic value, or -1 when no POLITIC.PAK was loaded
 */
gint
lf_location_get_politic_index(LfLocation *self);

/**
 * lf_location_get_climate_settings:
 * @self: an #LfLocation
 * @out_settings: (out caller-allocates): the settings for
 *   lf_location_get_climate_index()
 */
void
lf_location_get_climate_settings(
	LfLocation        *self,
	LfClimateSettings *out_settings
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfLocation, lf_location_unref)

/* ------------------------------------------------------------------ */

#define LF_TYPE_MAPS_FILE (lf_maps_file_get_type())

G_DECLARE_FINAL_TYPE(LfMapsFile, lf_maps_file, LF, MAPS_FILE, GObject)

/**
 * LfMapsFile:
 *
 * MAPS.BSA: four name-directory records per region, in the order
 * MAPPITEM (exterior records), MAPDITEM (dungeon records), MAPTABLE
 * (17-byte summaries) and MAPNAMES (32-byte names).  Regions are
 * decoded on first use and cached; the cache makes the object unsafe
 * to share between threads without locking.
 *
 * Climate and politic lookups use CLIMATE.PAK and POLITIC.PAK, which
 * lf_maps_file_new_from_file() loads from MAPS.BSA's directory.
 * Ported from Daggerfall Unity's MapsFile (MIT).
 */

/**
 * lf_maps_file_new_from_bytes:
 * @bytes: the whole MAPS.BSA
 * @error: return location for a #GError
 *
 * No PAK files are attached; see lf_maps_file_set_climate_pak().
 *
 * Returns: (transfer full) (nullable): the file, or %NULL with
 *   %LF_ERROR_INVALID_DATA when the BSA is malformed or not a name
 *   directory
 */
LfMapsFile *
lf_maps_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_maps_file_new_from_file:
 * @path: path to MAPS.BSA
 * @error: return location for a #GError
 *
 * Also loads CLIMATE.PAK and POLITIC.PAK from the same directory
 * (names matched without regard to case).  A missing PAK is not an
 * error, its lookups then return -1; a malformed one is.
 *
 * Returns: (transfer full) (nullable): the file, or %NULL
 */
LfMapsFile *
lf_maps_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * LfDungeonLayoutFunc:
 * @location: the location being read, its classic dungeon layout in
 *   place (lf_location_get_dungeon_blocks())
 * @out_n_blocks: (out): blocks in the returned layout
 * @user_data: the data given to lf_maps_file_set_dungeon_layout_func()
 *
 * Decides a location's dungeon layout as it is read (Daggerfall Unity
 * applies SmallerDungeons in MapsFile.GetLocation).  Called from any
 * thread that reads a location (terrain prefetch threads included), so
 * it must be thread-safe.
 *
 * Returns: (transfer full) (nullable) (array length=out_n_blocks): a
 *   layout replacing the classic one, or %NULL to keep it; the blocks'
 *   names must point into @location's own names
 */
typedef LfDungeonBlock *(*LfDungeonLayoutFunc) (LfLocation *location,
                                                guint      *out_n_blocks,
                                                gpointer    user_data);

/**
 * lf_maps_file_set_dungeon_layout_func:
 * @self: an #LfMapsFile
 * @func: (scope notified) (closure user_data) (destroy destroy) (nullable):
 *   the layout decision, %NULL for classic layouts
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Locations read afterwards (lf_maps_file_get_location()) carry the
 * layout @func returns; locations read before keep theirs.
 */
void
lf_maps_file_set_dungeon_layout_func(
	LfMapsFile          *self,
	LfDungeonLayoutFunc  func,
	gpointer             user_data,
	GDestroyNotify       destroy
);

/**
 * lf_location_get_dungeon_layout_replaced:
 * @self: an #LfLocation
 *
 * Returns: whether the maps file's #LfDungeonLayoutFunc replaced the
 *   location's classic dungeon layout when it was read
 */
gboolean
lf_location_get_dungeon_layout_replaced(LfLocation *self);

/**
 * lf_maps_file_set_climate_pak:
 * @self: an #LfMapsFile
 * @pak: (nullable): CLIMATE.PAK
 */
void
lf_maps_file_set_climate_pak(
	LfMapsFile *self,
	LfPakFile  *pak
);

/**
 * lf_maps_file_get_climate_pak:
 * @self: an #LfMapsFile
 *
 * Returns: (transfer none) (nullable): CLIMATE.PAK
 */
LfPakFile *
lf_maps_file_get_climate_pak(LfMapsFile *self);

/**
 * lf_maps_file_set_politic_pak:
 * @self: an #LfMapsFile
 * @pak: (nullable): POLITIC.PAK
 */
void
lf_maps_file_set_politic_pak(
	LfMapsFile *self,
	LfPakFile  *pak
);

/**
 * lf_maps_file_get_politic_pak:
 * @self: an #LfMapsFile
 *
 * Returns: (transfer none) (nullable): POLITIC.PAK
 */
LfPakFile *
lf_maps_file_get_politic_pak(LfMapsFile *self);

/**
 * lf_maps_file_get_bsa:
 * @self: an #LfMapsFile
 *
 * Returns: (transfer none): the underlying archive
 */
LfBsaFile *
lf_maps_file_get_bsa(LfMapsFile *self);

/**
 * lf_maps_file_get_region_count:
 * @self: an #LfMapsFile
 *
 * Record count / 4, capped at %LF_MAPS_REGION_COUNT (the size of the
 * built-in name table).
 *
 * Returns: the number of regions (62 for the shipped file)
 */
guint
lf_maps_file_get_region_count(LfMapsFile *self);

/**
 * lf_maps_file_get_region_name:
 * @index: a region index
 *
 * The canonical region names compiled into FALL.EXE.
 *
 * Returns: (transfer none) (nullable): the name, or %NULL when @index
 *   is not below %LF_MAPS_REGION_COUNT
 */
const gchar *
lf_maps_file_get_region_name(guint index);

/**
 * lf_maps_file_get_region_index:
 * @name: a region name, compared without regard to ASCII case
 *
 * Returns: the region index, or -1 when unknown
 */
gint
lf_maps_file_get_region_index(const gchar *name);

/**
 * lf_maps_file_get_region_race:
 * @index: a region index
 *
 * MapsFile.RegionRaces: the name bank of the region's townsfolk.
 *
 * Returns: 0 for Breton, 1 for Redguard, -1 when @index is out of range
 */
gint
lf_maps_file_get_region_race(guint index);

/**
 * lf_maps_file_get_region_temple:
 * @index: a region index
 *
 * MapsFile.RegionTemples: the faction id of the region's main temple.
 *
 * Returns: the faction id (0 for none), or -1 when @index is out of range
 */
gint
lf_maps_file_get_region_temple(guint index);

/**
 * lf_maps_file_get_region:
 * @self: an #LfMapsFile
 * @index: a region index
 * @error: return location for a #GError
 *
 * Decodes MAPNAMES and MAPTABLE.  A region with any empty record has
 * no locations (Daggerfall Unity returns an empty DFRegion for these).
 *
 * Returns: (transfer full) (nullable): the region, or %NULL with
 *   %LF_ERROR_NOT_FOUND for a bad index or %LF_ERROR_INVALID_DATA when
 *   a count does not fit its record
 */
LfRegion *
lf_maps_file_get_region(
	LfMapsFile  *self,
	guint        index,
	GError     **error
);

/**
 * lf_maps_file_get_location:
 * @self: an #LfMapsFile
 * @region: a region index
 * @location: a location index inside @region
 * @error: return location for a #GError
 *
 * Decodes one location's exterior record and, when MAPDITEM holds one
 * for its location id, its dungeon.  Block names are resolved as in
 * MapsFile.ResolveRmbBlockName.
 *
 * Returns: (transfer full) (nullable): the location, or %NULL with
 *   %LF_ERROR_NOT_FOUND for a bad index or %LF_ERROR_INVALID_DATA when
 *   the record is truncated or references unknown block tables
 */
LfLocation *
lf_maps_file_get_location(
	LfMapsFile  *self,
	guint        region,
	guint        location,
	GError     **error
);

/**
 * lf_maps_file_find_location:
 * @self: an #LfMapsFile
 * @region_name: (nullable): restrict the search to this region, or
 *   %NULL to search every region in index order
 * @location_name: a location name
 * @out_region: (out) (optional): the region index
 * @out_location: (out) (optional): the location index
 * @error: return location for a #GError
 *
 * Both names are compared without regard to ASCII case; the first
 * match wins.
 *
 * Returns: %TRUE when found; %FALSE with %LF_ERROR_NOT_FOUND, or with
 *   %LF_ERROR_INVALID_DATA when a searched region is malformed
 */
gboolean
lf_maps_file_find_location(
	LfMapsFile   *self,
	const gchar  *region_name,
	const gchar  *location_name,
	guint        *out_region,
	guint        *out_location,
	GError      **error
);

/**
 * lf_maps_file_find_location_at_map_pixel:
 * @self: an #LfMapsFile
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 * @out_region: (out) (optional): the region index
 * @out_location: (out) (optional): the location index
 * @error: return location for a #GError
 *
 * ContentReader.HasLocation: finds the location whose map id's low 20
 * bits equal the map pixel id.
 *
 * Returns: %TRUE when found; %FALSE with %LF_ERROR_NOT_FOUND, or with
 *   %LF_ERROR_INVALID_DATA when a region is malformed
 */
gboolean
lf_maps_file_find_location_at_map_pixel(
	LfMapsFile  *self,
	gint         map_pixel_x,
	gint         map_pixel_y,
	guint       *out_region,
	guint       *out_location,
	GError     **error
);

/**
 * lf_maps_file_get_climate_index:
 * @self: an #LfMapsFile
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 *
 * MapsFile.GetClimateIndex: reads CLIMATE.PAK at (@map_pixel_x + 1,
 * @map_pixel_y) to line the PAK up with the height map.
 *
 * Returns: an #LfClimate value, or -1 out of range or without a PAK
 */
gint
lf_maps_file_get_climate_index(
	LfMapsFile *self,
	gint        map_pixel_x,
	gint        map_pixel_y
);

/**
 * lf_maps_file_get_politic_index:
 * @self: an #LfMapsFile
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 *
 * MapsFile.GetPoliticIndex: reads POLITIC.PAK at (@map_pixel_x + 1,
 * @map_pixel_y).
 *
 * Returns: region index + 128 on land, 64 on water, or -1 out of
 *   range or without a PAK
 */
gint
lf_maps_file_get_politic_index(
	LfMapsFile *self,
	gint        map_pixel_x,
	gint        map_pixel_y
);

/**
 * lf_maps_file_get_region_for_map_pixel:
 * @self: an #LfMapsFile
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 *
 * The politic index minus 128, as the travel map and talk system use
 * it.
 *
 * Returns: the region index, or -1 for water, out-of-range pixels or
 *   without POLITIC.PAK
 */
gint
lf_maps_file_get_region_for_map_pixel(
	LfMapsFile *self,
	gint        map_pixel_x,
	gint        map_pixel_y
);

/**
 * lf_maps_file_get_world_climate_settings:
 * @world_climate: a CLIMATE.PAK value (223-232); others give the
 *   temperate woodland defaults
 * @out_settings: (out caller-allocates): the settings
 *
 * MapsFile.GetWorldClimateSettings.
 */
void
lf_maps_file_get_world_climate_settings(
	gint               world_climate,
	LfClimateSettings *out_settings
);

/**
 * lf_maps_file_set_world_data:
 * @self: an #LfMapsFile
 * @world_data: (nullable): the world-data overrides to serve, or %NULL
 *   for MAPS.BSA alone
 *
 * Serves @self through @world_data (M9 U9.5): every region also lists
 * the locations mods add (after its own, in name order),
 * lf_maps_file_get_location() returns a location's override when there
 * is one, and a replaced location's region summary follows it.  The
 * decoded regions are dropped now and whenever @world_data changes.
 */
void
lf_maps_file_set_world_data(
	LfMapsFile  *self,
	LfWorldData *world_data
);

/**
 * lf_maps_file_get_world_data:
 * @self: an #LfMapsFile
 *
 * Returns: (transfer none) (nullable): the attached overrides
 */
LfWorldData *
lf_maps_file_get_world_data(LfMapsFile *self);

/**
 * lf_maps_file_get_classic_location_count:
 * @self: an #LfMapsFile
 * @region: a region index
 *
 * Returns: how many of @region's locations MAPS.BSA holds; the ones
 *   after them were added by world data (0 for a bad region)
 */
guint
lf_maps_file_get_classic_location_count(
	LfMapsFile *self,
	guint       region
);

G_END_DECLS

#endif /* LF_MAPS_FILE_H */
