/*
 * lf-maps-file.c - MAPS.BSA region and location reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/MapsFile.cs,
 * DFRegion.cs and DFLocation.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * Daggerfall Unity reads with a BinaryReader inside try/catch and turns
 * any exception into an empty result.  Here every read goes through
 * LfBinReader, every count is checked against the bytes left before
 * anything is allocated, and every table index is range-checked, so a
 * malformed record becomes LF_ERROR_INVALID_DATA instead.
 *
 * M9 (U9.5): with a world-data registry attached
 * (lf_maps_file_set_world_data()) a region is MAPS.BSA's plus what the
 * mods add (WorldDataReplacement.GetDFRegionAdditionalLocationData) and
 * a location is the override when there is one (GetDFLocationReplacement
 * Data); the region's summary of a replaced location follows the
 * override, so the travel map, the overworld and the location agree.
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"
#include "formats/lf-maps-file-private.h"

#include <string.h>

/* record order inside each region's group of four */
#define RECORD_PITEM  (0)   /* MAPPITEM: exterior location records */
#define RECORD_DITEM  (1)   /* MAPDITEM: dungeon records */
#define RECORD_TABLE  (2)   /* MAPTABLE: 17-byte summaries */
#define RECORD_NAMES  (3)   /* MAPNAMES: 32-byte names */
#define RECORDS_PER_REGION (4)

#define NAME_SIZE            (32)
#define MAP_TABLE_SIZE       (17)
#define DOOR_SIZE            (6)
#define RECORD_HEADER_SIZE   (112)
#define BUILDING_HEADER_SIZE (7)    /* u16 count + 5 unknown bytes */
#define BUILDING_SIZE        (26)
#define EXTERIOR_DATA_SIZE   (416)
#define DUNGEON_HEADER_SIZE  (17)
#define DUNGEON_OFFSET_SIZE  (8)
#define DUNGEON_BLOCK_SIZE   (4)

/* classic's Orsinium fix: one border block overlaps another */
#define ORSINIUM_LOCATION_ID   (50015)
#define ORSINIUM_BLOCK         (13)
#define ORSINIUM_BLOCK_Z       (-2)

#define TEMPLE_BLOCK_A (13)
#define TEMPLE_BLOCK_B (14)

G_DEFINE_ENUM_TYPE(LfLocationType, lf_location_type,
	G_DEFINE_ENUM_VALUE(LF_LOCATION_TYPE_TOWN_CITY, "town-city"),
	G_DEFINE_ENUM_VALUE(LF_LOCATION_TYPE_TOWN_HAMLET, "town-hamlet"),
	G_DEFINE_ENUM_VALUE(LF_LOCATION_TYPE_TOWN_VILLAGE, "town-village"),
	G_DEFINE_ENUM_VALUE(LF_LOCATION_TYPE_HOME_FARMS, "home-farms"),
	G_DEFINE_ENUM_VALUE(LF_LOCATION_TYPE_DUNGEON_LABYRINTH, "dungeon-labyrinth"),
	G_DEFINE_ENUM_VALUE(LF_LOCATION_TYPE_RELIGION_TEMPLE, "religion-temple"),
	G_DEFINE_ENUM_VALUE(LF_LOCATION_TYPE_TAVERN, "tavern"),
	G_DEFINE_ENUM_VALUE(LF_LOCATION_TYPE_DUNGEON_KEEP, "dungeon-keep"),
	G_DEFINE_ENUM_VALUE(LF_LOCATION_TYPE_HOME_WEALTHY, "home-wealthy"),
	G_DEFINE_ENUM_VALUE(LF_LOCATION_TYPE_RELIGION_CULT, "religion-cult"),
	G_DEFINE_ENUM_VALUE(LF_LOCATION_TYPE_DUNGEON_RUIN, "dungeon-ruin"),
	G_DEFINE_ENUM_VALUE(LF_LOCATION_TYPE_HOME_POOR, "home-poor"),
	G_DEFINE_ENUM_VALUE(LF_LOCATION_TYPE_GRAVEYARD, "graveyard"),
	G_DEFINE_ENUM_VALUE(LF_LOCATION_TYPE_COVEN, "coven"),
	G_DEFINE_ENUM_VALUE(LF_LOCATION_TYPE_HOME_YOUR_SHIPS, "home-your-ships"),
	G_DEFINE_ENUM_VALUE(LF_LOCATION_TYPE_NONE, "none"))

G_DEFINE_ENUM_TYPE(LfDungeonType, lf_dungeon_type,
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_TYPE_CRYPT, "crypt"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_TYPE_ORC_STRONGHOLD, "orc-stronghold"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_TYPE_HUMAN_STRONGHOLD, "human-stronghold"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_TYPE_PRISON, "prison"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_TYPE_DESECRATED_TEMPLE, "desecrated-temple"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_TYPE_MINE, "mine"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_TYPE_NATURAL_CAVE, "natural-cave"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_TYPE_COVEN, "coven"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_TYPE_VAMPIRE_HAUNT, "vampire-haunt"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_TYPE_LABORATORY, "laboratory"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_TYPE_HARPY_NEST, "harpy-nest"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_TYPE_RUINED_CASTLE, "ruined-castle"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_TYPE_SPIDER_NEST, "spider-nest"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_TYPE_GIANT_STRONGHOLD, "giant-stronghold"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_TYPE_DRAGONS_DEN, "dragons-den"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_TYPE_BARBARIAN_STRONGHOLD, "barbarian-stronghold"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_TYPE_VOLCANIC_CAVES, "volcanic-caves"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_TYPE_SCORPION_NEST, "scorpion-nest"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_TYPE_CEMETERY, "cemetery"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_TYPE_NO_DUNGEON, "no-dungeon"))

G_DEFINE_ENUM_TYPE(LfClimate, lf_climate,
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_OCEAN, "ocean"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_DESERT, "desert"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_DESERT2, "desert2"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_MOUNTAIN, "mountain"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_RAINFOREST, "rainforest"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_SWAMP, "swamp"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_SUBTROPICAL, "subtropical"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_MOUNTAIN_WOODS, "mountain-woods"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_WOODLANDS, "woodlands"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_HAUNTED_WOODLANDS, "haunted-woodlands"))

G_DEFINE_ENUM_TYPE(LfClimateBaseType, lf_climate_base_type,
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_BASE_TYPE_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_BASE_TYPE_DESERT, "desert"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_BASE_TYPE_MOUNTAIN, "mountain"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_BASE_TYPE_TEMPERATE, "temperate"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_BASE_TYPE_SWAMP, "swamp"))

/* ------------------------------------------------------------------ */
/* Built-in tables (FALL.EXE, via MapsFile.cs)                          */

static const gchar * const region_names[LF_MAPS_REGION_COUNT] = {
	"Alik'r Desert", "Dragontail Mountains", "Glenpoint Foothills", "Daggerfall Bluffs",
	"Yeorth Burrowland", "Dwynnen", "Ravennian Forest", "Devilrock",
	"Malekna Forest", "Isle of Balfiera", "Bantha", "Dak'fron",
	"Islands in the Western Iliac Bay", "Tamarilyn Point", "Lainlyn Cliffs", "Bjoulsae River",
	"Wrothgarian Mountains", "Daggerfall", "Glenpoint", "Betony", "Sentinel", "Anticlere", "Lainlyn", "Wayrest",
	"Gen Tem High Rock village", "Gen Rai Hammerfell village", "Orsinium Area", "Skeffington Wood",
	"Hammerfell bay coast", "Hammerfell sea coast", "High Rock bay coast", "High Rock sea coast",
	"Northmoor", "Menevia", "Alcaire", "Koegria", "Bhoriane", "Kambria", "Phrygias", "Urvaius",
	"Ykalon", "Daenia", "Shalgora", "Abibon-Gora", "Kairou", "Pothago", "Myrkwasa", "Ayasofya",
	"Tigonus", "Kozanset", "Satakalaam", "Totambu", "Mournoth", "Ephesus", "Santaki", "Antiphyllos",
	"Bergama", "Gavaudon", "Tulune", "Glenumbra Moors", "Ilessan Hills", "Cybiades"
};

/* 0 = Breton, 1 = Redguard name bank */
static const guint8 region_races[LF_MAPS_REGION_COUNT] = {
	1, 1, 0, 0, 0, 0, 0, 1, 1, 0, 1, 1, 0, 0, 1,
	0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 1, 0, 0, 1, 1,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1,
	1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0,
	0, 1
};

/* temple faction ids */
static const gint region_temples[LF_MAPS_REGION_COUNT] = {
	106,  82,   0,   0,   0,  98,   0,  0,   0,  92,
	  0, 106,   0,   0,   0,  84,  36,  36,  84,  88,
	 82,  88,  98,  92,   0,   0,  82,  0,   0,   0,
	  0,   0,  88,  94,  36,  94, 106, 84, 106, 106,
	 88,  98,  82,  98,  84,  94,  36, 88,  94,  36,
	 98,  84, 106,  88, 106,  88,  92, 84,  98,  88,
	 82,  94
};

/* RMB block name prefixes, indexed by a block's index byte */
static const gchar * const rmb_block_prefixes[] = {
	"TVRN", "GENR", "RESI", "WEAP", "ARMR", "ALCH", "BANK", "BOOK",
	"CLOT", "FURN", "GEMS", "LIBR", "PAWN", "TEMP", "TEMP", "PALA",
	"FARM", "DUNG", "CAST", "MANR", "SHRI", "RUIN", "SHCK", "GRVE",
	"FILL", "KRAV", "KDRA", "KOWL", "KMOO", "KCAN", "KFLA", "KHOR",
	"KROS", "KWHE", "KSCA", "KHAW", "MAGE", "THIE", "DARK", "FIGH",
	"CUST", "WALL", "MARK", "SHIP", "WITC"
};

/* second letter of an RMB name */
static const gchar letter2_table[4] = { 'A', 'L', 'M', 'S' };

/* RDB block name letters, indexed by bits 11-15 of a dungeon block */
static const gchar rdb_block_letters[6] = { 'N', 'W', 'L', 'S', 'B', 'M' };

/* ------------------------------------------------------------------ */
/* LfRegion                                                             */

/* struct _LfRegion lives in formats/lf-maps-file-private.h */

G_DEFINE_BOXED_TYPE(LfRegion, lf_region, lf_region_ref, lf_region_unref)

static LfRegion *
region_new(
	guint index,
	guint n_locations
){
	LfRegion *self;

	self = g_new0(LfRegion, 1);
	self->ref_count = 1;
	self->index = index;
	self->n_locations = n_locations;
	self->locations = g_new0(LfLocationSummary, MAX(n_locations, 1));
	self->names = g_new0(gchar *, (gsize)n_locations + 1);
	return self;
}

LfRegion *
lf_region_ref(LfRegion *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_region_unref(LfRegion *self)
{
	g_return_if_fail(self != NULL);
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->locations);
	g_strfreev(self->names);
	g_free(self);
}

guint
lf_region_get_index(LfRegion *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->index;
}

const gchar *
lf_region_get_name(LfRegion *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return region_names[self->index];
}

guint
lf_region_get_location_count(LfRegion *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->n_locations;
}

const LfLocationSummary *
lf_region_get_locations(
	LfRegion *self,
	guint    *n_locations
){
	g_return_val_if_fail(self != NULL, NULL);

	if (n_locations != NULL)
		*n_locations = self->n_locations;
	return self->locations;
}

const LfLocationSummary *
lf_region_get_location(
	LfRegion *self,
	guint     index
){
	g_return_val_if_fail(self != NULL, NULL);

	if (index >= self->n_locations)
		return NULL;
	return &self->locations[index];
}

gboolean
lf_region_find_location(
	LfRegion    *self,
	const gchar *name,
	guint       *out_index
){
	guint i;

	g_return_val_if_fail(self != NULL, FALSE);
	g_return_val_if_fail(name != NULL, FALSE);

	for (i = 0; i < self->n_locations; i++) {
		if (g_ascii_strcasecmp(self->locations[i].name, name) == 0) {
			if (out_index != NULL)
				*out_index = i;
			return TRUE;
		}
	}
	return FALSE;
}

gboolean
lf_region_find_location_by_map_id(
	LfRegion *self,
	gint32    map_id,
	guint    *out_index
){
	guint i;

	g_return_val_if_fail(self != NULL, FALSE);

	for (i = 0; i < self->n_locations; i++) {
		if (self->locations[i].map_id == map_id) {
			if (out_index != NULL)
				*out_index = i;
			return TRUE;
		}
	}
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* LfLocation                                                           */

/* struct _LfLocation lives in formats/lf-maps-file-private.h */

G_DEFINE_BOXED_TYPE(LfLocation, lf_location, lf_location_ref, lf_location_unref)

static LfLocation *
location_new(void)
{
	LfLocation *self;

	self = g_new0(LfLocation, 1);
	self->ref_count = 1;
	self->climate = -1;
	self->politic = -1;
	return self;
}

LfLocation *
lf_location_ref(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

static void
location_free(LfLocation *self)
{
	g_free(self->name);
	g_free(self->exterior_name);
	g_free(self->doors);
	g_free(self->buildings);
	g_free(self->another_name);
	g_strfreev(self->block_names);
	g_free(self->dungeon_name);
	g_free(self->dungeon_blocks);
	g_strfreev(self->dungeon_block_names);
	g_free(self);
}

void
lf_location_unref(LfLocation *self)
{
	g_return_if_fail(self != NULL);
	if (g_atomic_int_dec_and_test(&self->ref_count))
		location_free(self);
}

const gchar *
lf_location_get_name(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->name;
}

const gchar *
lf_location_get_region_name(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return region_names[self->region_index];
}

guint
lf_location_get_region_index(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->region_index;
}

guint
lf_location_get_location_index(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->location_index;
}

const LfLocationSummary *
lf_location_get_summary(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return &self->summary;
}

const LfLocationRecordHeader *
lf_location_get_exterior_header(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return &self->exterior_header;
}

const LfLocationDoor *
lf_location_get_exterior_doors(
	LfLocation *self,
	guint      *n_doors
){
	g_return_val_if_fail(self != NULL, NULL);

	if (n_doors != NULL)
		*n_doors = self->n_doors;
	return self->doors;
}

const LfLocationBuilding *
lf_location_get_buildings(
	LfLocation *self,
	guint      *n_buildings
){
	g_return_val_if_fail(self != NULL, NULL);

	if (n_buildings != NULL)
		*n_buildings = self->n_buildings;
	return self->buildings;
}

const gchar *
lf_location_get_another_name(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->another_name;
}

gint32
lf_location_get_exterior_map_id(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->exterior_map_id;
}

guint32
lf_location_get_exterior_location_id(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->exterior_location_id;
}

guint
lf_location_get_width(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->width;
}

guint
lf_location_get_height(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->height;
}

guint8
lf_location_get_port_town_and_unknown(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->port_town;
}

gboolean
lf_location_is_port_town(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->port_town != 0;
}

guint8
lf_location_get_letter1(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->letter1;
}

const gchar * const *
lf_location_get_block_names(
	LfLocation *self,
	guint      *n_names
){
	g_return_val_if_fail(self != NULL, NULL);

	if (n_names != NULL)
		*n_names = (guint)self->width * self->height;
	return (const gchar * const *)self->block_names;
}

const gchar *
lf_location_get_block_name(
	LfLocation *self,
	guint       x,
	guint       y
){
	g_return_val_if_fail(self != NULL, NULL);

	if (x >= self->width || y >= self->height)
		return NULL;
	return self->block_names[y * self->width + x];
}

gboolean
lf_location_get_block_raw(
	LfLocation *self,
	guint       x,
	guint       y,
	guint8     *block_index,
	guint8     *block_number,
	guint8     *block_character
){
	guint i;

	g_return_val_if_fail(self != NULL, FALSE);

	if (x >= self->width || y >= self->height)
		return FALSE;

	i = y * self->width + x;
	if (block_index != NULL)
		*block_index = self->block_index[i];
	if (block_number != NULL)
		*block_number = self->block_number[i];
	if (block_character != NULL)
		*block_character = self->block_character[i];
	return TRUE;
}

gboolean
lf_location_has_custom_position(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, FALSE);

	if (self->width != 1 || self->height != 1)
		return FALSE;
	return g_str_has_prefix(self->block_names[0], "CUST");
}

gboolean
lf_location_has_dungeon(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->has_dungeon;
}

const LfLocationRecordHeader *
lf_location_get_dungeon_header(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->has_dungeon ? &self->dungeon_header : NULL;
}

const LfDungeonBlock *
lf_location_get_dungeon_blocks(
	LfLocation *self,
	guint      *n_blocks
){
	g_return_val_if_fail(self != NULL, NULL);

	if (n_blocks != NULL)
		*n_blocks = self->n_dungeon_blocks;
	return self->dungeon_blocks;
}

gint
lf_location_get_climate_index(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, -1);
	return self->climate;
}

gint
lf_location_get_politic_index(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, -1);
	return self->politic;
}

void
lf_location_get_climate_settings(
	LfLocation        *self,
	LfClimateSettings *out_settings
){
	g_return_if_fail(self != NULL);
	lf_maps_file_get_world_climate_settings(self->climate, out_settings);
}

/* ------------------------------------------------------------------ */
/* LfMapsFile                                                           */

struct _LfMapsFile {
	GObject     parent_instance;

	LfBsaFile  *bsa;
	guint       region_count;
	GMutex      regions_lock;                    /* guards the lazy regions */
	LfRegion   *regions[LF_MAPS_REGION_COUNT];   /* decoded on demand */
	LfPakFile  *climate;
	LfPakFile  *politic;

	/* the dungeon layout decision (thread-safe by its contract) */
	LfDungeonLayoutFunc layout_func;
	gpointer            layout_data;
	GDestroyNotify      layout_destroy;

	/* M9 (U9.5): world-data overrides, guarded by regions_lock */
	LfWorldData *world_data;                          /* owned, nullable */
	gulong       changed_id;
	guint        classic_counts[LF_MAPS_REGION_COUNT]; /* MAPS.BSA's locations */
	GPtrArray   *added[LF_MAPS_REGION_COUNT];          /* LfLocation, after the classic ones */
};

G_DEFINE_FINAL_TYPE(LfMapsFile, lf_maps_file, G_TYPE_OBJECT)

static void
lf_maps_file_finalize(GObject *object)
{
	LfMapsFile *self;
	guint i;

	self = LF_MAPS_FILE(object);
	lf_maps_file_set_world_data(self, NULL);
	for (i = 0; i < LF_MAPS_REGION_COUNT; i++) {
		g_clear_pointer(&self->regions[i], lf_region_unref);
		g_clear_pointer(&self->added[i], g_ptr_array_unref);
	}
	g_clear_object(&self->bsa);
	g_clear_object(&self->climate);
	g_clear_object(&self->politic);
	if (self->layout_destroy != NULL)
		self->layout_destroy(self->layout_data);
	g_mutex_clear(&self->regions_lock);

	G_OBJECT_CLASS(lf_maps_file_parent_class)->finalize(object);
}

static void
lf_maps_file_class_init(LfMapsFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_maps_file_finalize;
}

static void
lf_maps_file_init(LfMapsFile *self)
{
	g_mutex_init(&self->regions_lock);
}

LfMapsFile *
lf_maps_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfMapsFile) self = NULL;
	g_autoptr(LfBsaFile) bsa = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);

	bsa = lf_bsa_file_new_from_bytes(bytes, "MAPS.BSA", error);
	if (bsa == NULL)
		return NULL;

	if (lf_bsa_file_get_directory_type(bsa) != LF_BSA_DIRECTORY_NAME) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "MAPS.BSA: expected a name directory");
		return NULL;
	}

	self = (LfMapsFile *)g_object_new(LF_TYPE_MAPS_FILE, NULL);
	self->bsa = (LfBsaFile *)g_steal_pointer(&bsa);

	/* DFU: RegionCount = Count / 4; its name table has 62 entries */
	self->region_count = MIN(lf_bsa_file_get_count(self->bsa) / RECORDS_PER_REGION,
	                         (guint)LF_MAPS_REGION_COUNT);
	return (LfMapsFile *)g_steal_pointer(&self);
}

/*
 * load_sibling_pak:
 * Loads @name from @dir when it exists.  Absent is fine (*out stays
 * NULL); present but unreadable or malformed is an error.
 */
static gboolean
load_sibling_pak(
	const gchar  *dir,
	const gchar  *name,
	LfPakFile   **out,
	GError      **error
){
	g_autofree gchar *path = NULL;

	*out = NULL;
	path = lf_fs_find_child_ci(dir, name);
	if (path == NULL)
		return TRUE;

	*out = lf_pak_file_new_from_file(path, error);
	return *out != NULL;
}

LfMapsFile *
lf_maps_file_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autoptr(GMappedFile) mapped = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfMapsFile) self = NULL;
	g_autofree gchar *dir = NULL;

	g_return_val_if_fail(path != NULL, NULL);

	mapped = g_mapped_file_new(path, FALSE, error);
	if (mapped == NULL)
		return NULL;

	bytes = g_mapped_file_get_bytes(mapped);
	self = lf_maps_file_new_from_bytes(bytes, error);
	if (self == NULL)
		return NULL;

	dir = g_path_get_dirname(path);
	if (!load_sibling_pak(dir, "CLIMATE.PAK", &self->climate, error))
		return NULL;
	if (!load_sibling_pak(dir, "POLITIC.PAK", &self->politic, error))
		return NULL;

	return (LfMapsFile *)g_steal_pointer(&self);
}

void
lf_maps_file_set_climate_pak(
	LfMapsFile *self,
	LfPakFile  *pak
){
	g_return_if_fail(LF_IS_MAPS_FILE(self));
	g_return_if_fail(pak == NULL || LF_IS_PAK_FILE(pak));
	g_set_object(&self->climate, pak);
}

LfPakFile *
lf_maps_file_get_climate_pak(LfMapsFile *self)
{
	g_return_val_if_fail(LF_IS_MAPS_FILE(self), NULL);
	return self->climate;
}

void
lf_maps_file_set_politic_pak(
	LfMapsFile *self,
	LfPakFile  *pak
){
	g_return_if_fail(LF_IS_MAPS_FILE(self));
	g_return_if_fail(pak == NULL || LF_IS_PAK_FILE(pak));
	g_set_object(&self->politic, pak);
}

LfPakFile *
lf_maps_file_get_politic_pak(LfMapsFile *self)
{
	g_return_val_if_fail(LF_IS_MAPS_FILE(self), NULL);
	return self->politic;
}

LfBsaFile *
lf_maps_file_get_bsa(LfMapsFile *self)
{
	g_return_val_if_fail(LF_IS_MAPS_FILE(self), NULL);
	return self->bsa;
}

guint
lf_maps_file_get_region_count(LfMapsFile *self)
{
	g_return_val_if_fail(LF_IS_MAPS_FILE(self), 0);
	return self->region_count;
}

const gchar *
lf_maps_file_get_region_name(guint index)
{
	if (index >= LF_MAPS_REGION_COUNT)
		return NULL;
	return region_names[index];
}

gint
lf_maps_file_get_region_index(const gchar *name)
{
	gint i;

	g_return_val_if_fail(name != NULL, -1);

	for (i = 0; i < LF_MAPS_REGION_COUNT; i++) {
		if (g_ascii_strcasecmp(region_names[i], name) == 0)
			return i;
	}
	return -1;
}

gint
lf_maps_file_get_region_race(guint index)
{
	if (index >= LF_MAPS_REGION_COUNT)
		return -1;
	return (gint)region_races[index];
}

gint
lf_maps_file_get_region_temple(guint index)
{
	if (index >= LF_MAPS_REGION_COUNT)
		return -1;
	return region_temples[index];
}

/* ------------------------------------------------------------------ */
/* Decoding                                                             */

/*
 * read_name:
 * A 32-byte NUL-padded name.  DFU scans for the terminator without a
 * bound and then caps MAPNAMES entries at 32 characters; the fixed
 * field gives the same names for the shipped data (two names fill all
 * 32 bytes) without reading into the next field.  DFU decodes UTF-8 and
 * substitutes U+FFFD for invalid bytes; g_utf8_make_valid() does the same.
 */
static gchar *
read_name(LfBinReader *r)
{
	g_autofree gchar *raw = NULL;

	raw = lf_bin_reader_fixed_string(r, NAME_SIZE);
	return g_utf8_make_valid(raw, -1);
}

static gboolean
bad_index(
	GError      **error,
	const gchar  *what,
	guint         index
){
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "MAPS.BSA: no %s %u", what, index);
	return FALSE;
}

/*
 * region_record:
 * One of the four records of region @region.  The BSA guarantees the
 * record lies inside the archive.
 */
static GBytes *
region_record(
	LfMapsFile *self,
	guint       region,
	guint       which
){
	return lf_bsa_file_get_record(self->bsa, region * RECORDS_PER_REGION + which);
}

/*
 * decode_map_table:
 * One 17-byte MAPTABLE entry.  The bitfield arithmetic follows DFU
 * exactly, including the 32-bit wrap in (4 * bitfield) >> 27 that
 * isolates bits 25-29 as the location type.
 */
static void
decode_map_table(
	LfBinReader       *r,
	LfLocationSummary *s
){
	guint32 bitfield;
	gint32 raw_latitude;

	s->map_id = lf_bin_reader_i32(r);
	bitfield = lf_bin_reader_u32(r);
	s->longitude = (gint32)(bitfield & 0x1FFFFFFu) >> 8;
	s->location_type = (LfLocationType)((guint32)(4u * bitfield) >> 27);
	s->discovered = ((bitfield >> 24) & 0x40u) != 0;
	raw_latitude = lf_bin_reader_i32(r);
	s->latitude = (raw_latitude & 0xFFFFFF) >> 8;
	s->dungeon_type = (LfDungeonType)lf_bin_reader_u8(r);
	s->key = lf_bin_reader_u32(r);

	lf_map_coords_longitude_latitude_to_map_pixel(s->longitude, s->latitude,
	                                              &s->map_pixel_x, &s->map_pixel_y);
}

/*
 * decode_region:
 * MAPNAMES: u32 count + count 32-byte names.  MAPTABLE: count 17-byte
 * entries.  Counts are checked against the record sizes before
 * anything is allocated.
 */
static LfRegion *
decode_region(
	LfMapsFile  *self,
	guint        index,
	GError     **error
){
	g_autoptr(GBytes) names_rec = NULL;
	g_autoptr(GBytes) table_rec = NULL;
	g_autoptr(LfRegion) region = NULL;
	LfBinReader names;
	LfBinReader table;
	const guint8 *data;
	gsize length;
	guint32 count;
	guint i;
	gboolean empty;

	/* DFU's LoadRegion fails for a region with any empty record and
	 * GetRegion then hands out an empty DFRegion */
	empty = FALSE;
	for (i = 0; i < RECORDS_PER_REGION; i++) {
		if (lf_bsa_file_get_record_size(self->bsa, index * RECORDS_PER_REGION + i) == 0)
			empty = TRUE;
	}
	if (empty)
		return region_new(index, 0);

	names_rec = region_record(self, index, RECORD_NAMES);
	table_rec = region_record(self, index, RECORD_TABLE);

	data = (const guint8 *)g_bytes_get_data(names_rec, &length);
	lf_bin_reader_init(&names, data, length);
	count = lf_bin_reader_u32(&names);
	if (!lf_bin_reader_check(&names, "MAPS.BSA MAPNAMES", error))
		return NULL;
	if ((guint64)count * NAME_SIZE > (guint64)lf_bin_reader_remaining(&names) ||
	    count > G_MAXUINT - 1) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "MAPS.BSA: region %u lists %u names in a %" G_GSIZE_FORMAT "-byte MAPNAMES",
		            index, count, length);
		return NULL;
	}

	data = (const guint8 *)g_bytes_get_data(table_rec, &length);
	lf_bin_reader_init(&table, data, length);
	if ((guint64)count * MAP_TABLE_SIZE > (guint64)length) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "MAPS.BSA: region %u MAPTABLE holds fewer than %u entries",
		            index, count);
		return NULL;
	}

	region = region_new(index, count);
	for (i = 0; i < count; i++) {
		region->names[i] = read_name(&names);
		decode_map_table(&table, &region->locations[i]);
		region->locations[i].name = region->names[i];
	}
	if (!lf_bin_reader_check(&names, "MAPS.BSA MAPNAMES", error) ||
	    !lf_bin_reader_check(&table, "MAPS.BSA MAPTABLE", error))
		return NULL;

	return (LfRegion *)g_steal_pointer(&region);
}

/* TRUE when @region already lists @name or @map_id (lock held) */
static gboolean
region_has(
	LfRegion    *region,
	guint        n,
	const gchar *name,
	gint32       map_id
){
	guint i;

	for (i = 0; i < n; i++) {
		if (region->locations[i].map_id == map_id || g_strcmp0(region->names[i], name) == 0)
			return TRUE;
	}
	return FALSE;
}

/*
 * apply_world_data:
 * The region @classic (consumed) with the registry's view laid on: the
 * summary of each replaced location taken from its override, then every
 * new location appended (AddLocationToRegion).  DFU throws on a new
 * location whose map id or name the region already has; here that one
 * location is skipped with a warning and the region still loads.  The
 * new locations are kept, placed, in self->added[@index].
 */
static LfRegion *
apply_world_data(
	LfMapsFile *self,
	LfRegion   *classic,
	guint       index
){
	g_autoptr(GPtrArray) news = NULL;
	g_autoptr(GPtrArray) placed = NULL;
	LfRegion *region;
	guint n;
	guint i;

	/* replaced locations: their summary and name follow the override */
	for (i = 0; i < classic->n_locations; i++) {
		g_autoptr(LfLocation) loc = NULL;

		loc = lf_world_data_lookup_location(self->world_data, index, i);
		if (loc == NULL)
			continue;
		g_free(classic->names[i]);
		classic->names[i] = g_strdup(loc->name);
		classic->locations[i] = loc->summary;
		classic->locations[i].name = classic->names[i];
	}

	news = lf_world_data_get_new_locations(self->world_data, index);
	if (news->len == 0)
		return classic;

	/* the region grows: copy the classic tables into bigger ones */
	region = lf_region_new_private(index, classic->n_locations + news->len);
	for (i = 0; i < classic->n_locations; i++) {
		region->names[i] = g_strdup(classic->names[i]);
		region->locations[i] = classic->locations[i];
		region->locations[i].name = region->names[i];
	}
	n = classic->n_locations;
	lf_region_unref(classic);

	placed = g_ptr_array_new_with_free_func((GDestroyNotify)lf_location_unref);
	for (i = 0; i < news->len; i++) {
		LfLocation *loc;
		LfLocation *copy;

		loc = (LfLocation *)g_ptr_array_index(news, i);
		if (region_has(region, n, loc->name, loc->summary.map_id)) {
			g_warning("world data: region %u already has a location named \"%s\" or with map id %d;"
			          " the new location is skipped", index, loc->name, (gint)loc->summary.map_id);
			continue;
		}
		copy = lf_location_copy(loc);
		copy->region_index = index;
		copy->location_index = n;
		copy->exterior_header.unknown2 = n;
		region->names[n] = g_strdup(copy->name);
		region->locations[n] = copy->summary;
		region->locations[n].name = region->names[n];
		g_ptr_array_add(placed, copy);
		n++;
	}
	region->n_locations = n;
	g_clear_pointer(&self->added[index], g_ptr_array_unref);
	self->added[index] = (GPtrArray *)g_steal_pointer(&placed);
	g_debug("world data: region %u has %u new location(s)", index, self->added[index]->len);
	return region;
}

LfRegion *
lf_maps_file_get_region(
	LfMapsFile  *self,
	guint        index,
	GError     **error
){
	LfRegion *region;

	g_return_val_if_fail(LF_IS_MAPS_FILE(self), NULL);

	if (index >= self->region_count) {
		bad_index(error, "region", index);
		return NULL;
	}

	/* the overworld's streaming worker samples beside the main thread
	 * (M7 contract): one decode per region, under the lock */
	g_mutex_lock(&self->regions_lock);
	if (self->regions[index] == NULL) {
		region = decode_region(self, index, error);
		if (region == NULL) {
			g_mutex_unlock(&self->regions_lock);
			return NULL;
		}
		self->classic_counts[index] = region->n_locations;
		if (self->world_data != NULL)
			region = apply_world_data(self, region, index);
		self->regions[index] = region;
	}
	region = lf_region_ref(self->regions[index]);
	g_mutex_unlock(&self->regions_lock);
	return region;
}

/*
 * read_record_element:
 * Doors (u32 count + 6-byte entries) followed by the 112-byte
 * LocationRecordElementHeader.  @doors may be NULL to discard them.
 */
static gboolean
read_record_element(
	LfBinReader             *r,
	LfLocationRecordHeader  *header,
	gchar                  **location_name,
	LfLocationDoor         **doors,
	guint                   *n_doors,
	GError                 **error
){
	guint32 door_count;
	guint32 i;

	door_count = lf_bin_reader_u32(r);
	if (!lf_bin_reader_check(r, "MAPS.BSA location record", error))
		return FALSE;
	if ((guint64)door_count * DOOR_SIZE + RECORD_HEADER_SIZE >
	    (guint64)lf_bin_reader_remaining(r)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "MAPS.BSA: location record with %u doors is truncated", door_count);
		return FALSE;
	}

	if (doors != NULL) {
		*doors = g_new0(LfLocationDoor, MAX(door_count, 1));
		*n_doors = door_count;
	}
	for (i = 0; i < door_count; i++) {
		LfLocationDoor door;

		door.building_data_index = lf_bin_reader_u16(r);
		door.null_value = lf_bin_reader_u8(r);
		door.mask = lf_bin_reader_u8(r);
		door.unknown1 = lf_bin_reader_u8(r);
		door.unknown2 = lf_bin_reader_u8(r);
		if (doors != NULL)
			(*doors)[i] = door;
	}

	/* LocationRecordElementHeader; the always-one and null fields are
	 * skipped */
	lf_bin_reader_skip(r, 4 + 2 + 1);          /* AlwaysOne1, NullValue1-2 */
	header->x = lf_bin_reader_i32(r);
	lf_bin_reader_skip(r, 4);                  /* NullValue3 */
	header->y = lf_bin_reader_i32(r);
	header->is_exterior = lf_bin_reader_u16(r);
	lf_bin_reader_skip(r, 2);                  /* NullValue4 */
	header->unknown1 = lf_bin_reader_u32(r);
	header->unknown2 = lf_bin_reader_u32(r);
	lf_bin_reader_skip(r, 2);                  /* AlwaysOne2 */
	header->location_id = lf_bin_reader_u16(r);
	lf_bin_reader_skip(r, 4);                  /* NullValue5 */
	header->is_interior = lf_bin_reader_u16(r);
	header->exterior_location_id = lf_bin_reader_u32(r);
	lf_bin_reader_skip(r, 26);                 /* NullValue6 */
	*location_name = read_name(r);
	lf_bin_reader_skip(r, 9);                  /* Unknown3 */
	header->location_name = *location_name;

	return lf_bin_reader_check(r, "MAPS.BSA location record header", error);
}

/*
 * resolve_rmb_block_name:
 * MapsFile.ResolveRmbBlockName.  prefix + letter1 + letter2 + number +
 * ".RMB" where letter1 is Letter1ForRMBName when the character has bit
 * 0x10 (else 'A'), letter2 is "ALMS"[(byte)(2 * character) >> 6] (the
 * byte truncation drops bit 7) and temples (index 13/14) use a letter
 * from the low nibble followed by the unpadded number, every other
 * block a number padded to two digits.
 *
 * DFU builds letter1 with char.ConvertFromUtf32, so codes above 127
 * become the matching U+0080-U+00FF character; that is reproduced in
 * UTF-8.  A zero code would put a NUL inside the C# string; it is
 * dropped here instead.
 */
static gchar *
resolve_rmb_block_name(
	guint8   letter1_code,
	guint8   block_index,
	guint8   block_number,
	guint8   block_character,
	GError **error
){
	GString *name;

	if (block_index >= G_N_ELEMENTS(rmb_block_prefixes)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "MAPS.BSA: RMB block index %u out of range", block_index);
		return NULL;
	}

	name = g_string_new(rmb_block_prefixes[block_index]);

	if ((block_character & 0x10) != 0) {
		if (letter1_code != 0)
			g_string_append_unichar(name, (gunichar)letter1_code);
	} else {
		g_string_append_c(name, 'A');
	}

	g_string_append_c(name, letter2_table[(guint8)(2 * block_character) >> 6]);

	if (block_index == TEMPLE_BLOCK_A || block_index == TEMPLE_BLOCK_B) {
		g_string_append_c(name, (gchar)((block_character & 0x0F) + 'A'));
		g_string_append_printf(name, "%u", (guint)block_number);
	} else {
		g_string_append_printf(name, "%02u", (guint)block_number);
	}

	g_string_append(name, ".RMB");
	return g_string_free(name, FALSE);
}

/* copies one 64-byte block array; a short read leaves zeros and the
 * reader's sticky failure is reported by the caller */
static void
read_block_bytes(
	LfBinReader *r,
	guint8      *dst
){
	const guint8 *p;

	p = lf_bin_reader_bytes(r, LF_LOCATION_MAX_BLOCKS);
	if (p != NULL)
		memcpy(dst, p, LF_LOCATION_MAX_BLOCKS);
}

/*
 * read_exterior:
 * MapsFile.ReadMapPItem.  The record is found through the offset table
 * at the start of MAPPITEM: entry @location plus the table size.
 */
static gboolean
read_exterior(
	LfLocation    *loc,
	GBytes        *pitem,
	guint32        location_count,
	GError       **error
){
	LfBinReader r;
	const guint8 *data;
	gsize length;
	guint32 offset;
	guint64 target;
	guint16 building_count;
	guint total;
	guint i;

	data = (const guint8 *)g_bytes_get_data(pitem, &length);
	lf_bin_reader_init(&r, data, length);

	lf_bin_reader_seek(&r, (gsize)loc->location_index * 4);
	offset = lf_bin_reader_u32(&r);
	if (!lf_bin_reader_check(&r, "MAPS.BSA MAPPITEM offsets", error))
		return FALSE;

	target = (guint64)location_count * 4 + offset;
	if (target >= (guint64)length || !lf_bin_reader_seek(&r, (gsize)target)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "MAPS.BSA: location %u record offset %u is out of range",
		            loc->location_index, offset);
		return FALSE;
	}

	if (!read_record_element(&r, &loc->exterior_header, &loc->exterior_name,
	                         &loc->doors, &loc->n_doors, error))
		return FALSE;

	/* building list */
	building_count = lf_bin_reader_u16(&r);
	lf_bin_reader_skip(&r, 5);
	if (!lf_bin_reader_check(&r, "MAPS.BSA building list", error))
		return FALSE;
	if ((guint64)building_count * BUILDING_SIZE + EXTERIOR_DATA_SIZE >
	    (guint64)lf_bin_reader_remaining(&r)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "MAPS.BSA: building list of %u entries is truncated",
		            (guint)building_count);
		return FALSE;
	}

	loc->n_buildings = building_count;
	loc->buildings = g_new0(LfLocationBuilding, MAX((guint)building_count, 1));
	for (i = 0; i < building_count; i++) {
		LfLocationBuilding *b;

		b = &loc->buildings[i];
		b->name_seed = lf_bin_reader_u16(&r);
		b->service_time_limit = lf_bin_reader_u32(&r);
		b->unknown = lf_bin_reader_u16(&r);
		b->unknown2 = lf_bin_reader_u16(&r);
		b->unknown3 = lf_bin_reader_u32(&r);
		b->unknown4 = lf_bin_reader_u32(&r);
		b->faction_id = lf_bin_reader_u16(&r);
		b->sector = lf_bin_reader_i16(&r);
		b->location_id = lf_bin_reader_u16(&r);
		b->building_type = lf_bin_reader_u8(&r);
		b->quality = lf_bin_reader_u8(&r);
	}

	/* ExteriorData (416 bytes); note Letter1 is read before
	 * PortTownAndUnknown and Unknown3, unlike the declaration order */
	loc->another_name = read_name(&r);
	loc->exterior_map_id = lf_bin_reader_i32(&r);
	loc->exterior_location_id = lf_bin_reader_u32(&r);
	loc->width = lf_bin_reader_u8(&r);
	loc->height = lf_bin_reader_u8(&r);
	lf_bin_reader_skip(&r, 4);                 /* Unknown2 */
	loc->letter1 = lf_bin_reader_u8(&r);
	loc->port_town = lf_bin_reader_u8(&r);
	lf_bin_reader_skip(&r, 1);                 /* Unknown3 */
	read_block_bytes(&r, loc->block_index);
	read_block_bytes(&r, loc->block_number);
	read_block_bytes(&r, loc->block_character);
	/* Unknown4[34], NullValue1 u64, NullValue2 u8, Unknown5 u32[22],
	 * NullValue3[40], Unknown6 u32 */
	lf_bin_reader_skip(&r, 34 + 8 + 1 + 22 * 4 + 40 + 4);
	if (!lf_bin_reader_check(&r, "MAPS.BSA exterior data", error))
		return FALSE;

	/* the grid must fit the three 64-entry block arrays; DFU would
	 * throw on the out-of-range index */
	total = (guint)loc->width * loc->height;
	if (total > LF_LOCATION_MAX_BLOCKS) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "MAPS.BSA: exterior of %u x %u blocks exceeds %d",
		            (guint)loc->width, (guint)loc->height, LF_LOCATION_MAX_BLOCKS);
		return FALSE;
	}

	loc->block_names = g_new0(gchar *, (gsize)total + 1);
	for (i = 0; i < total; i++) {
		loc->block_names[i] = resolve_rmb_block_name(loc->letter1, loc->block_index[i],
		                                             loc->block_number[i],
		                                             loc->block_character[i], error);
		if (loc->block_names[i] == NULL)
			return FALSE;
	}
	return TRUE;
}

/*
 * read_dungeon:
 * MapsFile.ReadMapDItem.  MAPDITEM starts with u32 count and count
 * (u32 offset, u16 is-dungeon, u16 exterior location id) entries; the
 * entry whose exterior id equals the exterior record's LocationId
 * points (relative to the end of the table) at the dungeon record.
 */
static gboolean
read_dungeon(
	LfLocation  *loc,
	GBytes      *ditem,
	GError     **error
){
	LfBinReader r;
	const guint8 *data;
	gsize length;
	guint32 count;
	guint32 i;
	guint32 offset;
	guint64 target;
	gboolean found;
	guint16 block_count;

	data = (const guint8 *)g_bytes_get_data(ditem, &length);
	if (length == 0)
		return TRUE;
	lf_bin_reader_init(&r, data, length);

	count = lf_bin_reader_u32(&r);
	if (!lf_bin_reader_check(&r, "MAPS.BSA MAPDITEM", error))
		return FALSE;
	if ((guint64)count * DUNGEON_OFFSET_SIZE > (guint64)lf_bin_reader_remaining(&r)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "MAPS.BSA: MAPDITEM lists %u dungeons but is %" G_GSIZE_FORMAT " bytes",
		            count, length);
		return FALSE;
	}

	found = FALSE;
	offset = 0;
	for (i = 0; i < count && !found; i++) {
		guint16 exterior_id;

		offset = lf_bin_reader_u32(&r);
		lf_bin_reader_skip(&r, 2);             /* IsDungeon, always 1 */
		exterior_id = lf_bin_reader_u16(&r);
		if (exterior_id == loc->exterior_header.location_id)
			found = TRUE;
	}
	if (!found)
		return TRUE;

	target = 4 + (guint64)count * DUNGEON_OFFSET_SIZE + offset;
	if (target >= (guint64)length || !lf_bin_reader_seek(&r, (gsize)target)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "MAPS.BSA: dungeon record offset %u is out of range", offset);
		return FALSE;
	}

	if (!read_record_element(&r, &loc->dungeon_header, &loc->dungeon_name,
	                         NULL, NULL, error))
		return FALSE;

	/* DungeonHeader: NullValue1 u16, Unknown1 u32, Unknown2 u32,
	 * BlockCount u16, Unknown3[5] */
	lf_bin_reader_skip(&r, 2 + 4 + 4);
	block_count = lf_bin_reader_u16(&r);
	lf_bin_reader_skip(&r, 5);
	if (!lf_bin_reader_check(&r, "MAPS.BSA dungeon header", error))
		return FALSE;
	if ((guint64)block_count * DUNGEON_BLOCK_SIZE > (guint64)lf_bin_reader_remaining(&r)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "MAPS.BSA: dungeon block list of %u entries is truncated",
		            (guint)block_count);
		return FALSE;
	}

	loc->n_dungeon_blocks = block_count;
	loc->dungeon_blocks = g_new0(LfDungeonBlock, MAX((guint)block_count, 1));
	loc->dungeon_block_names = g_new0(gchar *, (gsize)block_count + 1);
	for (i = 0; i < block_count; i++) {
		LfDungeonBlock *b;
		guint16 bitfield;

		b = &loc->dungeon_blocks[i];
		b->x = lf_bin_reader_i8(&r);
		b->z = lf_bin_reader_i8(&r);
		bitfield = lf_bin_reader_u16(&r);
		b->block_number = (guint16)(bitfield & 0x3ff);
		b->is_starting_block = (bitfield & 0x400) == 0x400;
		b->block_index = (guint8)(bitfield >> 11);
		if (b->block_index >= G_N_ELEMENTS(rdb_block_letters)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "MAPS.BSA: RDB block letter index %u out of range",
			            (guint)b->block_index);
			return FALSE;
		}
		loc->dungeon_block_names[i] = g_strdup_printf("%c%07u.RDB",
		                                              rdb_block_letters[b->block_index],
		                                              (guint)b->block_number);
		b->block_name = loc->dungeon_block_names[i];
	}

	/* classic moves one Orsinium border block; DFU would throw when the
	 * layout is shorter, here the fix is simply not applied */
	if (loc->dungeon_header.location_id == ORSINIUM_LOCATION_ID &&
	    block_count > ORSINIUM_BLOCK)
		loc->dungeon_blocks[ORSINIUM_BLOCK].z = ORSINIUM_BLOCK_Z;

	loc->has_dungeon = TRUE;
	return TRUE;
}

/*
 * world_data_location:
 * The override of @region / @location, or the added location at that
 * index, as a private copy; NULL for MAPS.BSA's own record.
 */
static LfLocation *
world_data_location(
	LfMapsFile *self,
	guint       region,
	guint       location
){
	LfLocation *loc;

	loc = NULL;
	g_mutex_lock(&self->regions_lock);
	if (self->world_data != NULL) {
		loc = lf_world_data_lookup_location(self->world_data, region, location);
		if (loc == NULL && self->added[region] != NULL && location >= self->classic_counts[region] &&
		    location - self->classic_counts[region] < self->added[region]->len)
			loc = lf_location_copy((LfLocation *)g_ptr_array_index(self->added[region],
			                                                       location - self->classic_counts[region]));
	}
	g_mutex_unlock(&self->regions_lock);
	return loc;
}

LfLocation *
lf_maps_file_get_location(
	LfMapsFile  *self,
	guint        region,
	guint        location,
	GError     **error
){
	g_autoptr(LfRegion) reg = NULL;
	g_autoptr(GBytes) pitem = NULL;
	g_autoptr(GBytes) ditem = NULL;
	g_autoptr(LfLocation) loc = NULL;
	gint x;
	gint y;

	g_return_val_if_fail(LF_IS_MAPS_FILE(self), NULL);

	reg = lf_maps_file_get_region(self, region, error);
	if (reg == NULL)
		return NULL;
	if (location >= reg->n_locations) {
		bad_index(error, "location", location);
		return NULL;
	}

	/* M9 (U9.5): a replaced or added location comes from world data */
	loc = world_data_location(self, region, location);
	if (loc != NULL)
		goto finish;

	loc = location_new();
	loc->region_index = region;
	loc->location_index = location;
	loc->name = g_strdup(reg->names[location]);
	loc->summary = reg->locations[location];
	loc->summary.name = loc->name;

	pitem = region_record(self, region, RECORD_PITEM);
	ditem = region_record(self, region, RECORD_DITEM);
	if (!read_exterior(loc, pitem, self->classic_counts[region], error))
		return NULL;
	if (!read_dungeon(loc, ditem, error))
		return NULL;

finish:
	/* MapsFile.ReadClimatePoliticData samples WITHOUT the +1 X shift;
	 * a world-data location keeps the climate and politics it carries */
	x = loc->summary.map_pixel_x;
	y = loc->summary.map_pixel_y;
	if (self->climate != NULL && loc->climate < 0)
		loc->climate = lf_pak_file_get_value(self->climate, x, y);
	if (self->politic != NULL && loc->politic < 0)
		loc->politic = lf_pak_file_get_value(self->politic, x, y);

	/* the dungeon layout decision (smaller dungeons), on the read record */
	if (loc->has_dungeon && self->layout_func != NULL) {
		LfDungeonBlock *layout;
		guint n;

		n = 0;
		layout = self->layout_func(loc, &n, self->layout_data);
		if (layout != NULL && n > 0) {
			g_free(loc->dungeon_blocks);
			loc->dungeon_blocks = layout;
			loc->n_dungeon_blocks = n;
			loc->layout_replaced = TRUE;
		} else {
			g_free(layout);
		}
	}

	return (LfLocation *)g_steal_pointer(&loc);
}

void
lf_maps_file_set_dungeon_layout_func(
	LfMapsFile          *self,
	LfDungeonLayoutFunc  func,
	gpointer             user_data,
	GDestroyNotify       destroy
){
	g_return_if_fail(LF_IS_MAPS_FILE(self));

	if (self->layout_destroy != NULL)
		self->layout_destroy(self->layout_data);
	self->layout_func = func;
	self->layout_data = user_data;
	self->layout_destroy = destroy;
}

gboolean
lf_location_get_dungeon_layout_replaced(LfLocation *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->layout_replaced;
}

gboolean
lf_maps_file_find_location(
	LfMapsFile   *self,
	const gchar  *region_name,
	const gchar  *location_name,
	guint        *out_region,
	guint        *out_location,
	GError      **error
){
	guint first;
	guint last;
	guint r;

	g_return_val_if_fail(LF_IS_MAPS_FILE(self), FALSE);
	g_return_val_if_fail(location_name != NULL, FALSE);

	first = 0;
	last = self->region_count;
	if (region_name != NULL) {
		gint index;

		index = lf_maps_file_get_region_index(region_name);
		if (index < 0 || (guint)index >= self->region_count) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "MAPS.BSA: no region \"%s\"", region_name);
			return FALSE;
		}
		first = (guint)index;
		last = first + 1;
	}

	for (r = first; r < last; r++) {
		g_autoptr(LfRegion) region = NULL;
		guint index;

		region = lf_maps_file_get_region(self, r, error);
		if (region == NULL)
			return FALSE;
		if (lf_region_find_location(region, location_name, &index)) {
			if (out_region != NULL)
				*out_region = r;
			if (out_location != NULL)
				*out_location = index;
			return TRUE;
		}
	}

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
	            "MAPS.BSA: no location \"%s\"", location_name);
	return FALSE;
}

gboolean
lf_maps_file_find_location_at_map_pixel(
	LfMapsFile  *self,
	gint         map_pixel_x,
	gint         map_pixel_y,
	guint       *out_region,
	guint       *out_location,
	GError     **error
){
	gint id;
	guint r;

	g_return_val_if_fail(LF_IS_MAPS_FILE(self), FALSE);

	id = lf_map_coords_get_map_pixel_id(map_pixel_x, map_pixel_y);
	for (r = 0; r < self->region_count; r++) {
		g_autoptr(LfRegion) region = NULL;
		guint i;

		region = lf_maps_file_get_region(self, r, error);
		if (region == NULL)
			return FALSE;
		for (i = 0; i < region->n_locations; i++) {
			if ((region->locations[i].map_id & 0x000fffff) == id) {
				if (out_region != NULL)
					*out_region = r;
				if (out_location != NULL)
					*out_location = i;
				return TRUE;
			}
		}
	}

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
	            "MAPS.BSA: no location at map pixel %d,%d", map_pixel_x, map_pixel_y);
	return FALSE;
}

gint
lf_maps_file_get_climate_index(
	LfMapsFile *self,
	gint        map_pixel_x,
	gint        map_pixel_y
){
	g_return_val_if_fail(LF_IS_MAPS_FILE(self), -1);

	if (self->climate == NULL)
		return -1;
	/* +1 on X lines the PAK up with the height map */
	return lf_pak_file_get_value(self->climate, map_pixel_x + 1, map_pixel_y);
}

gint
lf_maps_file_get_politic_index(
	LfMapsFile *self,
	gint        map_pixel_x,
	gint        map_pixel_y
){
	g_return_val_if_fail(LF_IS_MAPS_FILE(self), -1);

	if (self->politic == NULL)
		return -1;
	return lf_pak_file_get_value(self->politic, map_pixel_x + 1, map_pixel_y);
}

gint
lf_maps_file_get_region_for_map_pixel(
	LfMapsFile *self,
	gint        map_pixel_x,
	gint        map_pixel_y
){
	gint politic;
	gint region;

	g_return_val_if_fail(LF_IS_MAPS_FILE(self), -1);

	politic = lf_maps_file_get_politic_index(self, map_pixel_x, map_pixel_y);
	if (politic < 0)
		return -1;
	region = politic - 128;
	if (region < 0 || (guint)region >= self->region_count)
		return -1;
	return region;
}

void
lf_maps_file_get_world_climate_settings(
	gint               world_climate,
	LfClimateSettings *out_settings
){
	LfClimateSettings s;

	g_return_if_fail(out_settings != NULL);

	/* FactionFile.FactionRaces: Nord 0, Redguard 2, Breton 3 */
	s.world_climate = world_climate;
	switch (world_climate) {
	case LF_CLIMATE_OCEAN:
		s.climate_type = LF_CLIMATE_BASE_TYPE_SWAMP;
		s.ground_archive = 402;
		s.nature_archive = 504;   /* Nature_TemperateWoodland */
		s.sky_base = 24;
		s.people = 3;
		break;
	case LF_CLIMATE_DESERT:
	case LF_CLIMATE_DESERT2:
		s.climate_type = LF_CLIMATE_BASE_TYPE_DESERT;
		s.ground_archive = 2;
		s.nature_archive = 503;   /* Nature_Desert */
		s.sky_base = 8;
		s.people = 2;
		break;
	case LF_CLIMATE_MOUNTAIN:
		s.climate_type = LF_CLIMATE_BASE_TYPE_MOUNTAIN;
		s.ground_archive = 102;
		s.nature_archive = 510;   /* Nature_Mountains */
		s.sky_base = 0;
		s.people = 0;
		break;
	case LF_CLIMATE_RAINFOREST:
		s.climate_type = LF_CLIMATE_BASE_TYPE_SWAMP;
		s.ground_archive = 402;
		s.nature_archive = 500;   /* Nature_RainForest */
		s.sky_base = 24;
		s.people = 2;
		break;
	case LF_CLIMATE_SWAMP:
		s.climate_type = LF_CLIMATE_BASE_TYPE_SWAMP;
		s.ground_archive = 402;
		s.nature_archive = 502;   /* Nature_Swamp */
		s.sky_base = 24;
		s.people = 3;
		break;
	case LF_CLIMATE_SUBTROPICAL:
		s.climate_type = LF_CLIMATE_BASE_TYPE_DESERT;
		s.ground_archive = 2;
		s.nature_archive = 501;   /* Nature_SubTropical */
		s.sky_base = 24;
		s.people = 3;
		break;
	case LF_CLIMATE_MOUNTAIN_WOODS:
		s.climate_type = LF_CLIMATE_BASE_TYPE_TEMPERATE;
		s.ground_archive = 102;
		s.nature_archive = 506;   /* Nature_WoodlandHills */
		s.sky_base = 16;
		s.people = 3;
		break;
	case LF_CLIMATE_HAUNTED_WOODLANDS:
		s.climate_type = LF_CLIMATE_BASE_TYPE_TEMPERATE;
		s.ground_archive = 302;
		s.nature_archive = 508;   /* Nature_HauntedWoodlands */
		s.sky_base = 16;
		s.people = 3;
		break;
	case LF_CLIMATE_WOODLANDS:
	default:
		s.climate_type = LF_CLIMATE_BASE_TYPE_TEMPERATE;
		s.ground_archive = 302;
		s.nature_archive = 504;   /* Nature_TemperateWoodland */
		s.sky_base = 16;
		s.people = 3;
		break;
	}
	*out_settings = s;
}

/* ------------------------------------------------------------------ */
/* Private constructors (formats/lf-maps-file-private.h, M9 U9.5)        */

LfRegion *
lf_region_new_private(
	guint index,
	guint n_locations
){
	return region_new(index, n_locations);
}

LfLocation *
lf_location_new_private(void)
{
	return location_new();
}

void
lf_location_fix_pointers(LfLocation *self)
{
	guint i;

	g_return_if_fail(self != NULL);

	self->summary.name = self->name;
	self->exterior_header.location_name = self->exterior_name;
	self->dungeon_header.location_name = self->dungeon_name;
	for (i = 0; i < self->n_dungeon_blocks; i++)
		self->dungeon_blocks[i].block_name = self->dungeon_block_names != NULL
		                                     ? self->dungeon_block_names[i] : NULL;
}

LfLocation *
lf_location_copy(LfLocation *src)
{
	LfLocation *self;
	guint i;

	g_return_val_if_fail(src != NULL, NULL);

	/* plain values first, then every owned pointer replaced by a copy */
	self = location_new();
	*self = *src;
	self->ref_count = 1;
	self->name = g_strdup(src->name);
	self->exterior_name = g_strdup(src->exterior_name);
	self->doors = (LfLocationDoor *)g_memdup2(src->doors,
		sizeof(LfLocationDoor) * MAX(src->n_doors, 1));
	self->buildings = (LfLocationBuilding *)g_memdup2(src->buildings,
		sizeof(LfLocationBuilding) * MAX(src->n_buildings, 1));
	self->another_name = g_strdup(src->another_name);
	self->block_names = g_strdupv(src->block_names);
	self->dungeon_name = g_strdup(src->dungeon_name);
	self->dungeon_blocks = (LfDungeonBlock *)g_memdup2(src->dungeon_blocks,
		sizeof(LfDungeonBlock) * MAX(src->n_dungeon_blocks, 1));

	/* a replaced layout's names need not be dungeon_block_names: the
	 * copy owns one name per block of the layout it carries */
	self->dungeon_block_names = g_new0(gchar *, (gsize)src->n_dungeon_blocks + 1);
	for (i = 0; i < src->n_dungeon_blocks; i++)
		self->dungeon_block_names[i] = g_strdup(src->dungeon_blocks[i].block_name);
	lf_location_fix_pointers(self);
	return self;
}

/* ------------------------------------------------------------------ */
/* World data (M9 U9.5)                                                 */

/* LfWorldData::changed: regions are decoded again on next use */
static void
on_world_data_changed(
	LfWorldData *world_data,
	gpointer     user_data
){
	LfMapsFile *self;
	guint i;

	(void)world_data;
	self = LF_MAPS_FILE(user_data);
	g_mutex_lock(&self->regions_lock);
	for (i = 0; i < LF_MAPS_REGION_COUNT; i++) {
		g_clear_pointer(&self->regions[i], lf_region_unref);
		g_clear_pointer(&self->added[i], g_ptr_array_unref);
	}
	g_mutex_unlock(&self->regions_lock);
}

void
lf_maps_file_set_world_data(
	LfMapsFile  *self,
	LfWorldData *world_data
){
	LfWorldData *old;
	gulong old_id;
	guint i;

	g_return_if_fail(LF_IS_MAPS_FILE(self));
	g_return_if_fail(world_data == NULL || LF_IS_WORLD_DATA(world_data));

	g_mutex_lock(&self->regions_lock);
	old = self->world_data;
	old_id = self->changed_id;
	self->world_data = world_data != NULL ? (LfWorldData *)g_object_ref(world_data) : NULL;
	self->changed_id = 0;
	for (i = 0; i < LF_MAPS_REGION_COUNT; i++) {
		g_clear_pointer(&self->regions[i], lf_region_unref);
		g_clear_pointer(&self->added[i], g_ptr_array_unref);
	}
	g_mutex_unlock(&self->regions_lock);

	if (old != NULL) {
		g_signal_handler_disconnect(old, old_id);
		g_object_unref(old);
	}
	if (world_data != NULL)
		self->changed_id = g_signal_connect(world_data, "changed",
		                                    G_CALLBACK(on_world_data_changed), self);
}

LfWorldData *
lf_maps_file_get_world_data(LfMapsFile *self)
{
	g_return_val_if_fail(LF_IS_MAPS_FILE(self), NULL);
	return self->world_data;
}

guint
lf_maps_file_get_classic_location_count(
	LfMapsFile *self,
	guint       region
){
	g_autoptr(LfRegion) reg = NULL;
	guint count;

	g_return_val_if_fail(LF_IS_MAPS_FILE(self), 0);

	reg = lf_maps_file_get_region(self, region, NULL);
	if (reg == NULL)
		return 0;
	g_mutex_lock(&self->regions_lock);
	count = self->classic_counts[region];
	g_mutex_unlock(&self->regions_lock);
	return count;
}
