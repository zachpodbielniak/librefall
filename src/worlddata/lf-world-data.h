/*
 * lf-world-data.h - the world-data replacement layer (blocks, locations, buildings)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/Utility/AssetInjection/
 * WorldDataReplacement.cs (Hazelnut), Copyright (C) 2009-2023 Daggerfall
 * Workshop, MIT License.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WORLD_DATA_H
#define LF_WORLD_DATA_H

#include <glib-object.h>
#include "lf-types.h"
#include "formats/lf-block.h"
#include "formats/lf-blocks-file.h"
#include "formats/lf-maps-file.h"
#include "vfs/lf-vfs.h"

G_BEGIN_DECLS

/**
 * LF_WORLD_DATA_DIRECTORY:
 *
 * The directory, inside a mod's data directory and as the loose-file
 * directory's default name, that holds world-data files
 * (Daggerfall Unity's StreamingAssets/WorldData).
 */
#define LF_WORLD_DATA_DIRECTORY "WorldData"

/**
 * LF_WORLD_DATA_PRIORITY_MODS:
 *
 * The priority of the first mod's world data; the mod host gives every
 * later mod in the load order one more.
 */
#define LF_WORLD_DATA_PRIORITY_MODS (1000)

/**
 * LF_WORLD_DATA_PRIORITY_DFMOD:
 *
 * The priority of the first Daggerfall Unity .dfmod bundle's WorldData
 * assets (lf_dfmod_library_mount()); every later bundle gets one more.
 * Below %LF_WORLD_DATA_PRIORITY_MODS, so librefall mods win over
 * bundles, as their files do in the VFS.
 */
#define LF_WORLD_DATA_PRIORITY_DFMOD (500)

/**
 * LF_WORLD_DATA_PRIORITY_LOOSE:
 *
 * The priority of the loose-file directory (mods.world-data-path): as in
 * Daggerfall Unity, loose files win over every mod.
 */
#define LF_WORLD_DATA_PRIORITY_LOOSE (1000000)

/**
 * LF_WORLD_DATA_PRIORITY_ASSETS:
 *
 * The priority of the first downloaded asset pack's WorldData
 * directories (assets.dir, docs/assets/fetching.org); every later pack
 * in the catalogue's load order gets one more.  Below
 * %LF_WORLD_DATA_PRIORITY_LOOSE, so the player's own loose files still
 * win, and above the mods, as a pack's loose WorldData is in Daggerfall
 * Unity.
 */
#define LF_WORLD_DATA_PRIORITY_ASSETS (500000)

/**
 * LF_WORLD_DATA_PRIORITY_OWNER:
 *
 * Passed as a priority: use the priority registered for the owner with
 * lf_world_data_set_owner_priority(), or 0 for an unknown owner.
 */
#define LF_WORLD_DATA_PRIORITY_OWNER (G_MININT)

/**
 * LfWorldDataFormat:
 * @LF_WORLD_DATA_FORMAT_JSON: Daggerfall Unity's JSON (nick "json")
 * @LF_WORLD_DATA_FORMAT_YAML: the same tree written as YAML (nick "yaml")
 *
 * The text format of a world-data file.
 */
typedef enum {
	LF_WORLD_DATA_FORMAT_JSON,
	LF_WORLD_DATA_FORMAT_YAML
} LfWorldDataFormat;

GType lf_world_data_format_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WORLD_DATA_FORMAT (lf_world_data_format_get_type())

/**
 * LfWorldDataKind:
 * @LF_WORLD_DATA_KIND_BLOCK: a whole RMB or RDB block,
 *   `NAME.RMB.json` / `NAME.RDB.json` (nick "block")
 * @LF_WORLD_DATA_KIND_LOCATION: a replaced MAPS.BSA location,
 *   `location-REGION-INDEX.json` (nick "location")
 * @LF_WORLD_DATA_KIND_NEW_LOCATION: a location added to a region,
 *   `locationnew-NAME-REGION.json` (nick "new-location")
 * @LF_WORLD_DATA_KIND_BUILDING: one building of an RMB block,
 *   `NAME.RMB-INDEX-buildingRECORD.json` (nick "building")
 * @LF_WORLD_DATA_KIND_STATIONS: librefall's crafting station records,
 *   `stations-NAME.json` (nick "stations"; gaps G10, not a Daggerfall
 *   Unity file): stations placed in building interiors
 *
 * What a world-data file replaces or adds.
 */
typedef enum {
	LF_WORLD_DATA_KIND_BLOCK,
	LF_WORLD_DATA_KIND_LOCATION,
	LF_WORLD_DATA_KIND_NEW_LOCATION,
	LF_WORLD_DATA_KIND_BUILDING,
	LF_WORLD_DATA_KIND_STATIONS
} LfWorldDataKind;

GType lf_world_data_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WORLD_DATA_KIND (lf_world_data_kind_get_type())

/* ------------------------------------------------------------------ */
/* LfWorldDataStation (gaps, G10)                                      */
/* ------------------------------------------------------------------ */

#define LF_TYPE_WORLD_DATA_STATION (lf_world_data_station_get_type())

/**
 * LfWorldDataStation:
 * @station: the professions table's station id ("forge", "hearth", ...)
 * @block: (nullable): the RMB block whose building interior holds it
 *   (upper case), %NULL for the interiors of every block
 * @record: the building's subrecord in @block, -1 for every building
 * @location: (nullable): only in this location (by name), %NULL anywhere
 * @position: where it stands in the interior, in the block's record
 *   units (as RMB model and flat records place things: x, y down, z)
 *
 * One crafting station record of a `stations-NAME.json` world-data file
 * (gaps, G10: M13's world-data station records): the professions place
 * the stations of the interior the player enters.  A plain boxed copy.
 */
typedef struct {
	gchar  *station;
	gchar  *block;
	gint    record;
	gchar  *location;
	gfloat  position[3];
} LfWorldDataStation;

GType
lf_world_data_station_get_type(void) G_GNUC_CONST;

/**
 * lf_world_data_station_copy:
 * @self: a station record
 *
 * Returns: (transfer full): a copy
 */
LfWorldDataStation *
lf_world_data_station_copy(const LfWorldDataStation *self);

/**
 * lf_world_data_station_free:
 * @self: (nullable): a station record
 */
void
lf_world_data_station_free(LfWorldDataStation *self);

/**
 * lf_world_data_station_to_engine:
 * @self: a station record
 * @out: (out caller-allocates) (array fixed-size=3): its position in the
 *   interior's engine space (as the interior builder converts records)
 */
void
lf_world_data_station_to_engine(
	const LfWorldDataStation *self,
	gfloat                   *out
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfWorldDataStation, lf_world_data_station_free)

/* ------------------------------------------------------------------ */
/* LfWorldDataBuilding                                                 */
/* ------------------------------------------------------------------ */

#define LF_TYPE_WORLD_DATA_BUILDING (lf_world_data_building_get_type())

/**
 * LfWorldDataBuilding:
 *
 * One building of an RMB block as Daggerfall Unity's
 * BuildingReplacementData carries it: the faction, type, quality and
 * name seed of its building data entry, its subrecord (position,
 * exterior and interior records) and an optional 64 x 64 automap patch.
 * Reference counted and immutable.
 */
typedef struct _LfWorldDataBuilding LfWorldDataBuilding;

GType
lf_world_data_building_get_type(void) G_GNUC_CONST;

/**
 * lf_world_data_building_new_from_block:
 * @block: an RMB block
 * @record: the building (subrecord) index
 *
 * The building @record of @block as a replacement, e.g. to move it to
 * another block or change it programmatically before adding it.
 *
 * Returns: (transfer full) (nullable): the building, or %NULL when the
 *   block has no subrecord @record
 */
LfWorldDataBuilding *
lf_world_data_building_new_from_block(
	LfRmbBlock *block,
	guint       record
);

/**
 * lf_world_data_building_ref:
 * @self: a building
 *
 * Returns: (transfer full): @self
 */
LfWorldDataBuilding *
lf_world_data_building_ref(LfWorldDataBuilding *self);

/**
 * lf_world_data_building_unref:
 * @self: (transfer full): a building
 */
void
lf_world_data_building_unref(LfWorldDataBuilding *self);

/**
 * lf_world_data_building_get_faction_id:
 * @self: a building
 *
 * Returns: the faction (0: keep the block's)
 */
guint16
lf_world_data_building_get_faction_id(LfWorldDataBuilding *self);

/**
 * lf_world_data_building_get_building_type:
 * @self: a building
 *
 * Returns: the DFU BuildingTypes value, which always replaces the block's
 */
guint8
lf_world_data_building_get_building_type(LfWorldDataBuilding *self);

/**
 * lf_world_data_building_get_quality:
 * @self: a building
 *
 * Returns: the quality (0: keep the block's)
 */
guint8
lf_world_data_building_get_quality(LfWorldDataBuilding *self);

/**
 * lf_world_data_building_get_name_seed:
 * @self: a building
 *
 * Returns: the name seed (0: keep the block's)
 */
guint16
lf_world_data_building_get_name_seed(LfWorldDataBuilding *self);

/**
 * lf_world_data_building_get_block:
 * @self: a building
 *
 * The building's subrecord, held as subrecord 0 of a one-building block
 * (its building data entry 0 carries the four values above).
 *
 * Returns: (transfer none): the block
 */
LfRmbBlock *
lf_world_data_building_get_block(LfWorldDataBuilding *self);

/**
 * lf_world_data_building_get_automap:
 * @self: a building
 * @n_bytes: (out) (optional): 4096 when there is a patch, else 0
 *
 * The automap patch: every byte other than 30 replaces the block's.
 *
 * Returns: (transfer none) (nullable) (array length=n_bytes): the patch
 */
const guint8 *
lf_world_data_building_get_automap(
	LfWorldDataBuilding *self,
	guint               *n_bytes
);

/**
 * lf_world_data_building_apply:
 * @self: a building
 * @block: the RMB block to change (a private copy; blocks from a
 *   #LfBlocksFile are shared and must not be passed)
 * @record: the subrecord to replace
 * @keep_position: %TRUE to keep @block's position and rotation of the
 *   building (Daggerfall Unity's rule for a block that is itself an
 *   override), %FALSE to take the replacement's too (its rule for a
 *   classic block)
 *
 * Lays the building on @block: the exterior and interior records, the
 * building type, the non-zero faction, quality and name seed, and the
 * automap patch.  Nothing happens when @record is out of range.
 *
 * Returns: %TRUE when the building was applied
 */
gboolean
lf_world_data_building_apply(
	LfWorldDataBuilding *self,
	LfRmbBlock          *block,
	guint                record,
	gboolean             keep_position
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfWorldDataBuilding, lf_world_data_building_unref)

/* ------------------------------------------------------------------ */
/* LfWorldData                                                         */
/* ------------------------------------------------------------------ */

#define LF_TYPE_WORLD_DATA (lf_world_data_get_type())

G_DECLARE_FINAL_TYPE(LfWorldData, lf_world_data, LF, WORLD_DATA, GObject)

/**
 * lf_world_data_new:
 *
 * An empty override registry.  The game uses the one attached to its
 * #LfVfs (lf_world_data_get_for_vfs()), which mods fill as they load.
 *
 * Returns: (transfer full): a new registry
 */
LfWorldData *
lf_world_data_new(void);

/**
 * lf_world_data_get_for_vfs:
 * @vfs: the game's VFS
 *
 * The registry shared by everything that uses @vfs (mod host, session,
 * script API), created on first use and freed with @vfs.
 *
 * Returns: (transfer none): the registry
 */
LfWorldData *
lf_world_data_get_for_vfs(LfVfs *vfs);

/**
 * lf_world_data_file_kind:
 * @file_name: a world-data file name (no directory)
 * @out_kind: (out) (optional): what it holds
 * @out_variant: (out) (optional) (transfer full): its variant suffix,
 *   "" for none
 *
 * Classifies a file by Daggerfall Unity's naming:
 * `NAME.RMB[variant].json`, `NAME.RDB[variant].json`,
 * `location-R-I[variant].json`, `locationnew-NAME-R[variant].json` and
 * `NAME.RMB-I-buildingN[variant].json`, and librefall's own
 * `stations-NAME.json` (gaps); `.yaml` and `.yml` stand for
 * the same files written as YAML.  `region-R.json` (defined but never
 * read by Daggerfall Unity) is not a world-data file here either.
 *
 * Returns: %TRUE when @file_name is a world-data file
 */
gboolean
lf_world_data_file_kind(
	const gchar      *file_name,
	LfWorldDataKind  *out_kind,
	gchar           **out_variant
);

/**
 * lf_world_data_select_variant:
 * @self: a registry
 * @file_name: the file the data was registered as, without its variant
 *   suffix ("location-17-1231.json", "MAGEAA10.RMB.json",
 *   "MAGEAA10.RMB-1-building3.json", "locationnew-Name-17.json"); a block
 *   or building file followed by "@R-L" ("MAGEAA10.RMB.json@17-1231")
 *   chooses for that one location (lf_world_data_resolve_rmb_at())
 * @variant: the variant to make active, %NULL or "" for the plain data
 *
 * G7: Daggerfall Unity's quest world update, the engine's half: makes the
 * entries registered with the variant suffix @variant the winners for the
 * place @file_name names, instead of the plain ones (by priority as
 * always among them).  A variant nothing registered changes nothing (the
 * plain data stays).  Fires #LfWorldData::changed when the choice
 * changed; a location already built keeps its look until built again.
 * The choice is saved with the game (section "world-variants").
 *
 * Returns: %FALSE when @file_name names no place
 */
gboolean
lf_world_data_select_variant(
	LfWorldData *self,
	const gchar *file_name,
	const gchar *variant
);

/**
 * lf_world_data_get_variant:
 * @self: a registry
 * @file_name: as lf_world_data_select_variant()
 *
 * Returns: (transfer full) (nullable): the variant chosen for the place,
 *   "" for none, %NULL when @file_name names no place
 */
gchar *
lf_world_data_get_variant(
	LfWorldData *self,
	const gchar *file_name
);

/**
 * lf_world_data_list_variants:
 * @self: a registry
 *
 * Returns: (transfer full) (array zero-terminated=1): the choices made,
 *   "file\tvariant" each, sorted
 */
gchar **
lf_world_data_list_variants(LfWorldData *self);

/**
 * lf_world_data_world_update_file:
 * @line: a Daggerfall Unity quest line, "worldupdate ... variant V"
 * @out_variant: (out) (optional) (transfer full): the variant it names
 * @error: return location for a #GError, or %NULL
 *
 * G7: the file name lf_world_data_select_variant() takes for a quest's
 * world update (Daggerfall Unity's WorldUpdate action): "location at L in
 * region R" is `location-R-L.json`, "locationnew named N in region R"
 * `locationnew-N-R.json`, "blockAll B" `B.RMB.json`, "buildingAll B N"
 * `B.RMB-0-buildingN.json`; "block B at L in region R" and "building B N
 * at L in region R" choose for that location only and carry the suffix
 * `@R-L` (`B.RMB.json@R-L`).  A block name without an extension is an
 * RMB block.
 *
 * Returns: (transfer full) (nullable): the file name, %NULL (with
 *   LF_ERROR_INVALID_DATA) when @line is no world update
 */
gchar *
lf_world_data_world_update_file(
	const gchar  *line,
	gchar       **out_variant,
	GError      **error
);

/**
 * lf_world_data_apply_world_update:
 * @self: a registry
 * @line: a Daggerfall Unity quest line, "worldupdate ... variant V"
 * @error: return location for a #GError, or %NULL
 *
 * G7: a quest's WorldUpdate: lf_world_data_world_update_file() and
 * lf_world_data_select_variant() of what it names.  The quest machine's
 * world calls it when a quest runs the line; the choice is saved with the
 * game like any other.
 *
 * Returns: %FALSE (with LF_ERROR_INVALID_DATA) when @line is no world
 *   update or names no place
 */
gboolean
lf_world_data_apply_world_update(
	LfWorldData  *self,
	const gchar  *line,
	GError      **error
);

/**
 * lf_world_data_resolve_rmb_at:
 * @self: a registry
 * @name: the block's name ("MAGEAA10.RMB")
 * @block: the block as every location sees it (lf_blocks_file_get_rmb())
 * @region: the location's region index
 * @location: the location's index in its region
 *
 * G7: the block as one location sees it when a variant was chosen for
 * that location alone (a quest's "worldupdate block B at L in region R"
 * or "building B N at L in region R"): the block's variant, then the
 * buildings' variants laid on a copy.
 *
 * Returns: (transfer full) (nullable): the block for this location, %NULL
 *   when nothing was chosen for it (keep @block)
 */
LfRmbBlock *
lf_world_data_resolve_rmb_at(
	LfWorldData *self,
	const gchar *name,
	LfRmbBlock  *block,
	guint        region,
	guint        location
);

/**
 * lf_world_data_clear_variants:
 * @self: a registry
 *
 * Drops every chosen variant (a new game).
 */
void
lf_world_data_clear_variants(LfWorldData *self);

/**
 * lf_world_data_add_text:
 * @self: a registry
 * @file_name: the Daggerfall Unity file name the text was read as
 * @text: (array length=length) (element-type guint8): the file's text
 * @length: bytes of @text, or -1 when NUL-terminated
 * @owner: who registers it (a mod id, "loose", a script owner tag)
 * @priority: higher wins, or %LF_WORLD_DATA_PRIORITY_OWNER
 * @error: return location for a #GError, or %NULL
 *
 * Parses @text by the kind @file_name names and registers it.  Malformed
 * text registers nothing and is LF_ERROR_INVALID_DATA, so the game keeps
 * the classic (or the next) data; a name that is not a world-data file
 * is LF_ERROR_UNSUPPORTED.  A variant file (Daggerfall Unity's quest
 * world updates) is parsed but stays inactive until
 * lf_world_data_select_variant() chooses it.
 *
 * Returns: %TRUE when the override was registered
 */
gboolean
lf_world_data_add_text(
	LfWorldData   *self,
	const gchar   *file_name,
	const gchar   *text,
	gssize         length,
	const gchar   *owner,
	gint           priority,
	GError       **error
);

/**
 * lf_world_data_add_file:
 * @self: a registry
 * @path: a world-data file
 * @owner: who registers it
 * @priority: higher wins, or %LF_WORLD_DATA_PRIORITY_OWNER
 * @error: return location for a #GError, or %NULL
 *
 * lf_world_data_add_text() on the contents of @path, by its base name.
 *
 * Returns: %TRUE when the override was registered
 */
gboolean
lf_world_data_add_file(
	LfWorldData   *self,
	const gchar   *path,
	const gchar   *owner,
	gint           priority,
	GError       **error
);

/**
 * lf_world_data_load_directory:
 * @self: a registry
 * @directory: a directory of world-data files (not searched recursively)
 * @owner: who registers them
 * @priority: higher wins, or %LF_WORLD_DATA_PRIORITY_OWNER
 * @error: return location for a #GError, or %NULL
 *
 * Registers every world-data file of @directory in name order; other
 * files are ignored.  A file that fails is logged and kept in
 * lf_world_data_get_failures(); the others still load.  A missing
 * directory loads nothing and is not an error.
 *
 * Returns: the number of overrides registered, or -1 when @directory
 *   exists but cannot be read
 */
gint
lf_world_data_load_directory(
	LfWorldData   *self,
	const gchar   *directory,
	const gchar   *owner,
	gint           priority,
	GError       **error
);

/**
 * lf_world_data_get_failures:
 * @self: a registry
 *
 * Every world-data file that failed to load and was ignored, from the
 * loose directories (lf_world_data_load_directory()) and the .dfmod
 * bundles (lf_dfmod_library_mount()), each message prefixed by its
 * owner.
 *
 * Returns: (transfer none) (element-type GError): every file that failed
 *   to load, in order
 */
GPtrArray *
lf_world_data_get_failures(LfWorldData *self);

/**
 * lf_world_data_set_owner_priority:
 * @self: a registry
 * @owner: an owner
 * @priority: the priority %LF_WORLD_DATA_PRIORITY_OWNER resolves to
 *
 * Records @owner's place in the load order (the mod host does it for
 * every mod, so a mod's scripted overrides rank with its files).
 */
void
lf_world_data_set_owner_priority(
	LfWorldData *self,
	const gchar *owner,
	gint         priority
);

/**
 * lf_world_data_add_rmb_block:
 * @self: a registry
 * @block: the replacement (or new) block; its name is the key
 * @owner: who registers it
 * @priority: higher wins, or %LF_WORLD_DATA_PRIORITY_OWNER
 *
 * Registers @block (a reference is kept) for every location naming it.
 * A name BLOCKS.BSA lacks becomes a new block.
 */
void
lf_world_data_add_rmb_block(
	LfWorldData *self,
	LfRmbBlock  *block,
	const gchar *owner,
	gint         priority
);

/**
 * lf_world_data_add_rdb_block:
 * @self: a registry
 * @block: the replacement (or new) dungeon block; its name is the key
 * @owner: who registers it
 * @priority: higher wins, or %LF_WORLD_DATA_PRIORITY_OWNER
 */
void
lf_world_data_add_rdb_block(
	LfWorldData *self,
	LfRdbBlock  *block,
	const gchar *owner,
	gint         priority
);

/**
 * lf_world_data_add_location:
 * @self: a registry
 * @region: the region index
 * @location: the location index inside the region
 * @replacement: the location to serve instead (a copy is kept, with
 *   @region and @location as its indices)
 * @owner: who registers it
 * @priority: higher wins, or %LF_WORLD_DATA_PRIORITY_OWNER
 */
void
lf_world_data_add_location(
	LfWorldData *self,
	guint        region,
	guint        location,
	LfLocation  *replacement,
	const gchar *owner,
	gint         priority
);

/**
 * lf_world_data_add_new_location:
 * @self: a registry
 * @region: the region index
 * @location: the new location (a copy is kept); its name is the key
 * @owner: who registers it
 * @priority: higher wins, or %LF_WORLD_DATA_PRIORITY_OWNER
 *
 * Adds a location to @region.  New locations take the indices after the
 * region's classic ones in name order, so the same set of mods always
 * numbers them the same way.  Saves name places by map pixel and name,
 * never by these indices.
 */
void
lf_world_data_add_new_location(
	LfWorldData *self,
	guint        region,
	LfLocation  *location,
	const gchar *owner,
	gint         priority
);

/**
 * lf_world_data_add_building:
 * @self: a registry
 * @block_name: the RMB block (e.g. "TVRNAS01.RMB")
 * @record: the building's subrecord index
 * @building: the replacement (a reference is kept)
 * @owner: who registers it
 * @priority: higher wins, or %LF_WORLD_DATA_PRIORITY_OWNER
 */
void
lf_world_data_add_building(
	LfWorldData         *self,
	const gchar         *block_name,
	guint                record,
	LfWorldDataBuilding *building,
	const gchar         *owner,
	gint                 priority
);

/**
 * lf_world_data_add_stations:
 * @self: a registry
 * @name: the file's NAME (`stations-NAME.json`); a later registration of
 *   the same name by the same owner replaces it, other owners' by priority
 * @stations: (element-type LfWorldDataStation): the records (copied)
 * @owner: who registers them
 * @priority: higher wins, or %LF_WORLD_DATA_PRIORITY_OWNER
 *
 * Gaps (G10): registers a station file programmatically.
 */
void
lf_world_data_add_stations(
	LfWorldData *self,
	const gchar *name,
	GPtrArray   *stations,
	const gchar *owner,
	gint         priority
);

/**
 * lf_world_data_list_stations:
 * @self: a registry
 * @block_name: (nullable): the interior's RMB block
 * @record: the building's subrecord
 * @location: (nullable): the location's name
 *
 * Gaps (G10): the station records of the winning `stations-NAME` files
 * that stand in this building's interior (their block and record, or
 * every block or building, and their location or none).
 *
 * Returns: (transfer full) (element-type LfWorldDataStation): copies, in
 *   file name order then file order
 */
GPtrArray *
lf_world_data_list_stations(
	LfWorldData *self,
	const gchar *block_name,
	guint        record,
	const gchar *location
);

/**
 * lf_world_data_stations_file_name:
 * @name: the station file's name part
 * @format: JSON or YAML
 *
 * Returns: (transfer full): `stations-NAME.json` (or `.yaml`)
 */
gchar *
lf_world_data_stations_file_name(
	const gchar       *name,
	LfWorldDataFormat  format
);

/**
 * lf_world_data_remove:
 * @self: a registry
 * @kind: what to remove
 * @key: the block name (block), "R:I" (location), "R:NAME"
 *   (new-location) or "BLOCK:RECORD" (building)
 * @owner: (nullable): only @owner's entry, or %NULL for every owner's
 *
 * Returns: the number of entries removed
 */
guint
lf_world_data_remove(
	LfWorldData     *self,
	LfWorldDataKind  kind,
	const gchar     *key,
	const gchar     *owner
);

/**
 * lf_world_data_remove_owner:
 * @self: a registry
 * @owner: an owner
 *
 * Drops everything @owner registered (a mod being unloaded).
 *
 * Returns: the number of entries removed
 */
guint
lf_world_data_remove_owner(
	LfWorldData *self,
	const gchar *owner
);

/**
 * lf_world_data_clear:
 * @self: a registry
 *
 * Drops every override and failure.
 */
void
lf_world_data_clear(LfWorldData *self);

/**
 * lf_world_data_get_count:
 * @self: a registry
 * @kind: a kind
 *
 * Returns: the number of distinct keys of @kind that have an override
 */
guint
lf_world_data_get_count(
	LfWorldData     *self,
	LfWorldDataKind  kind
);

/**
 * lf_world_data_list:
 * @self: a registry
 * @kind: a kind
 *
 * Returns: (transfer full): the keys of @kind (as for
 *   lf_world_data_remove()) with an active override, sorted
 */
GStrv
lf_world_data_list(
	LfWorldData     *self,
	LfWorldDataKind  kind
);

/**
 * lf_world_data_get_owner:
 * @self: a registry
 * @kind: a kind
 * @key: a key as for lf_world_data_remove()
 *
 * Returns: (transfer full) (nullable): the owner whose entry wins
 */
gchar *
lf_world_data_get_owner(
	LfWorldData     *self,
	LfWorldDataKind  kind,
	const gchar     *key
);

/**
 * lf_world_data_lookup_rmb:
 * @self: a registry
 * @name: a block name (ASCII case-insensitive)
 *
 * Returns: (transfer full) (nullable): the winning RMB override
 */
LfRmbBlock *
lf_world_data_lookup_rmb(
	LfWorldData *self,
	const gchar *name
);

/**
 * lf_world_data_lookup_rdb:
 * @self: a registry
 * @name: a block name (ASCII case-insensitive)
 *
 * Returns: (transfer full) (nullable): the winning RDB override
 */
LfRdbBlock *
lf_world_data_lookup_rdb(
	LfWorldData *self,
	const gchar *name
);

/**
 * lf_world_data_lookup_building:
 * @self: a registry
 * @block_name: an RMB block name
 * @record: a subrecord index
 *
 * Returns: (transfer full) (nullable): the winning building override
 */
LfWorldDataBuilding *
lf_world_data_lookup_building(
	LfWorldData *self,
	const gchar *block_name,
	guint        record
);

/**
 * lf_world_data_lookup_location:
 * @self: a registry
 * @region: a region index
 * @location: a location index (classic or new)
 *
 * Returns: (transfer full) (nullable): a copy of the winning location
 *   override, its indices set
 */
LfLocation *
lf_world_data_lookup_location(
	LfWorldData *self,
	guint        region,
	guint        location
);

/**
 * lf_world_data_get_new_locations:
 * @self: a registry
 * @region: a region index
 *
 * The locations mods add to @region, in the order they are numbered.
 * Their location index is not set (the maps file assigns it).
 *
 * Returns: (transfer full) (element-type LfLocation): the locations
 */
GPtrArray *
lf_world_data_get_new_locations(
	LfWorldData *self,
	guint        region
);

/**
 * lf_world_data_has_block:
 * @self: a registry
 * @name: a block name
 *
 * Returns: %TRUE when an RMB or RDB override of @name is active
 */
gboolean
lf_world_data_has_block(
	LfWorldData *self,
	const gchar *name
);

/**
 * lf_world_data_resolve_rmb:
 * @self: a registry
 * @name: the block name
 * @classic: (nullable): the block BLOCKS.BSA holds under @name
 *
 * The block a location builds under @name, as Daggerfall Unity's
 * BlocksFile.GetBlock serves it: the winning block override (with each
 * building override laid on, keeping the override's positions), else
 * @classic with its building overrides laid on (positions included),
 * else @classic itself.
 *
 * Returns: (transfer full) (nullable): the block, %NULL when there is
 *   neither an override nor @classic
 */
LfRmbBlock *
lf_world_data_resolve_rmb(
	LfWorldData *self,
	const gchar *name,
	LfRmbBlock  *classic
);

/* ------------------------------------------------------------------ */
/* Reading and writing the file formats                                */
/* ------------------------------------------------------------------ */

/**
 * lf_world_data_format_for_file:
 * @file_name: a file name
 *
 * Returns: YAML for `.yaml` / `.yml`, JSON otherwise
 */
LfWorldDataFormat
lf_world_data_format_for_file(const gchar *file_name);

/**
 * lf_world_data_parse_rmb:
 * @text: the file's text
 * @length: bytes of @text, or -1 when NUL-terminated
 * @format: its format
 * @name: the block's name
 * @error: return location for a #GError, or %NULL
 *
 * Returns: (transfer full) (nullable): the block, or %NULL with
 *   LF_ERROR_INVALID_DATA
 */
LfRmbBlock *
lf_world_data_parse_rmb(
	const gchar        *text,
	gssize              length,
	LfWorldDataFormat   format,
	const gchar        *name,
	GError            **error
);

/**
 * lf_world_data_parse_rdb:
 * @text: the file's text
 * @length: bytes of @text, or -1 when NUL-terminated
 * @format: its format
 * @name: the block's name
 * @error: return location for a #GError, or %NULL
 *
 * Returns: (transfer full) (nullable): the block
 */
LfRdbBlock *
lf_world_data_parse_rdb(
	const gchar        *text,
	gssize              length,
	LfWorldDataFormat   format,
	const gchar        *name,
	GError            **error
);

/**
 * lf_world_data_parse_location:
 * @text: the file's text
 * @length: bytes of @text, or -1 when NUL-terminated
 * @format: its format
 * @region: the region it belongs to
 * @error: return location for a #GError, or %NULL
 *
 * Returns: (transfer full) (nullable): the location
 */
LfLocation *
lf_world_data_parse_location(
	const gchar        *text,
	gssize              length,
	LfWorldDataFormat   format,
	guint               region,
	GError            **error
);

/**
 * lf_world_data_parse_building:
 * @text: the file's text
 * @length: bytes of @text, or -1 when NUL-terminated
 * @format: its format
 * @error: return location for a #GError, or %NULL
 *
 * Returns: (transfer full) (nullable): the building
 */
LfWorldDataBuilding *
lf_world_data_parse_building(
	const gchar        *text,
	gssize              length,
	LfWorldDataFormat   format,
	GError            **error
);

/**
 * lf_world_data_dump_rmb:
 * @block: an RMB block
 * @index: the block's BLOCKS.BSA index (written as Index)
 * @format: the output format
 * @error: return location for a #GError, or %NULL
 *
 * @block as a Daggerfall Unity block file (`NAME.RMB.json`): loading it
 * back as an override builds exactly what @block builds.
 *
 * Returns: (transfer full) (nullable): the text
 */
gchar *
lf_world_data_dump_rmb(
	LfRmbBlock         *block,
	gint                index,
	LfWorldDataFormat   format,
	GError            **error
);

/**
 * lf_world_data_dump_rdb:
 * @block: an RDB block
 * @index: the block's BLOCKS.BSA index
 * @format: the output format
 * @error: return location for a #GError, or %NULL
 *
 * Returns: (transfer full) (nullable): the text
 */
gchar *
lf_world_data_dump_rdb(
	LfRdbBlock         *block,
	gint                index,
	LfWorldDataFormat   format,
	GError            **error
);

/**
 * lf_world_data_dump_location:
 * @location: a location
 * @format: the output format
 * @error: return location for a #GError, or %NULL
 *
 * @location as a `location-R-I.json` file.
 *
 * Returns: (transfer full) (nullable): the text
 */
gchar *
lf_world_data_dump_location(
	LfLocation         *location,
	LfWorldDataFormat   format,
	GError            **error
);

/**
 * lf_world_data_dump_building:
 * @block: an RMB block
 * @record: a subrecord index
 * @format: the output format
 * @error: return location for a #GError, or %NULL
 *
 * Building @record of @block as a `NAME.RMB-I-buildingN.json` file;
 * LF_ERROR_NOT_FOUND when the block has no such building.
 *
 * Returns: (transfer full) (nullable): the text
 */
gchar *
lf_world_data_dump_building(
	LfRmbBlock         *block,
	guint               record,
	LfWorldDataFormat   format,
	GError            **error
);

/**
 * lf_world_data_block_file_name:
 * @block_name: a block name
 * @format: the format
 *
 * Returns: (transfer full): `NAME.RMB.json` (or `.yaml`)
 */
gchar *
lf_world_data_block_file_name(
	const gchar       *block_name,
	LfWorldDataFormat  format
);

/**
 * lf_world_data_location_file_name:
 * @region: a region index
 * @location: a location index
 * @format: the format
 *
 * Returns: (transfer full): `location-R-I.json` (or `.yaml`)
 */
gchar *
lf_world_data_location_file_name(
	guint              region,
	guint              location,
	LfWorldDataFormat  format
);

/**
 * lf_world_data_new_location_file_name:
 * @name: the new location's file tag (any text without '-')
 * @region: a region index
 * @format: the format
 *
 * Returns: (transfer full): `locationnew-NAME-R.json` (or `.yaml`)
 */
gchar *
lf_world_data_new_location_file_name(
	const gchar       *name,
	guint              region,
	LfWorldDataFormat  format
);

/**
 * lf_world_data_building_file_name:
 * @block_name: an RMB block name
 * @block_index: its BLOCKS.BSA index
 * @record: a subrecord index
 * @format: the format
 *
 * Returns: (transfer full): `NAME.RMB-I-buildingN.json` (or `.yaml`)
 */
gchar *
lf_world_data_building_file_name(
	const gchar       *block_name,
	guint              block_index,
	guint              record,
	LfWorldDataFormat  format
);

G_END_DECLS

#endif /* LF_WORLD_DATA_H */
