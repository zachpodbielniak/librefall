/*
 * lf-building-directory.h - every building of a town: names, types, owners, hours
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.2 (m6-society), porting
 * Daggerfall Unity's BuildingDirectory, the building name generation of
 * DaggerfallBuilding / MacroHelper (BuildingName), the opening hours of
 * PlayerActivate (IsBuildingOpen, openHours / closeHours) and the
 * exterior automap's name plates (CreateBuildingNameplates) (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop).  See
 * docs/world/buildings.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BUILDING_DIRECTORY_H
#define LF_BUILDING_DIRECTORY_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "formats/lf-maps-file.h"
#include "formats/lf-blocks-file.h"
#include "world/lf-interior-builder.h"
#include "world/lf-world-time.h"
#include "hooks/lf-hook-bus.h"
#include "society/lf-faction-table.h"
#include "automap/lf-exterior-automap.h"
#include "vfs/lf-vfs.h"

G_BEGIN_DECLS

/**
 * LF_BUILDING_DIRECTORY_STATE_VERSION:
 *
 * Version of lf_building_directory_save_state()'s layout.
 */
#define LF_BUILDING_DIRECTORY_STATE_VERSION (1u)

/**
 * LF_BUILDING_KEY_NONE:
 *
 * The packed building key meaning "no building" (outside, a dungeon).
 */
#define LF_BUILDING_KEY_NONE (-1)

#define LF_TYPE_BUILDING_INFO (lf_building_info_get_type())

/**
 * LfBuildingInfo:
 * @key: the packed building key (lf_building_directory_make_key())
 * @block_x: RMB block column in the location's block grid
 * @block_y: RMB block row
 * @record: building subrecord index in the block
 * @building_type: the building's type
 * @faction_id: the owning faction (FACTION.TXT id; a shop's merchants,
 *   a guild hall's guild, a temple's deity, a house's family), 0 none
 * @quality: shop quality 1 .. 20 (DFU BuildingSummary.Quality)
 * @name_seed: the name seed of MAPS.BSA
 * @name: (nullable): the generated name ("The Black Bat Tavern",
 *   "Daggerfall Fighters Guild"), %NULL for residences
 * @position: (array fixed-size=3): the building's centre, engine space
 *   at the time the town was built (follows the floating origin only
 *   through lf_building_directory_translate())
 * @layout_x: name plate anchor on the town map, layout pixels from the
 *   left (as #LfExteriorAutomapBuilding)
 * @layout_y: name plate anchor, layout pixels from the top
 *
 * One building of the town (Daggerfall Unity's BuildingSummary plus the
 * generated name).  A boxed type.
 */
typedef struct {
	gint            key;
	guint           block_x;
	guint           block_y;
	guint           record;
	LfBuildingType  building_type;
	gint            faction_id;
	gint            quality;
	guint           name_seed;
	gchar          *name;
	gfloat          position[3];
	gfloat          layout_x;
	gfloat          layout_y;
} LfBuildingInfo;

GType
lf_building_info_get_type(void) G_GNUC_CONST;

/**
 * lf_building_info_copy:
 * @info: a building
 *
 * Returns: (transfer full): a copy
 */
LfBuildingInfo *
lf_building_info_copy(const LfBuildingInfo *info);

/**
 * lf_building_info_free:
 * @info: (nullable): a building from lf_building_info_copy()
 */
void
lf_building_info_free(LfBuildingInfo *info);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfBuildingInfo, lf_building_info_free)

#define LF_TYPE_BUILDING_DIRECTORY (lf_building_directory_get_type())

G_DECLARE_FINAL_TYPE(LfBuildingDirectory, lf_building_directory, LF, BUILDING_DIRECTORY, GObject)

/**
 * LfBuildingDirectory:
 *
 * The buildings of the town the player is in or at (Daggerfall Unity's
 * BuildingDirectory): every building of the location's RMB blocks with
 * its type, owner faction, quality, generated name and position.  The
 * session owns one (lf_session_get_buildings()) that follows the
 * location of the player's map pixel; the talk window's "where is"
 * lists, the merchants, the quest places, the locked-door rules and the
 * exterior automap's name plates read it.
 *
 * It implements #LfAutomapNameProvider: discovered buildings (and quest
 * places, lf_building_directory_set_custom_name()) get their names on
 * the town map, other public buildings their type, residences none.
 *
 * Names follow Daggerfall Unity's GenerateBuildingName: taverns and
 * shops from the name words of the user's FALL.EXE (two parts drawn
 * with classic's random stream seeded by the building's name seed, a
 * NAMEGEN first name for "%ef", the town for "%cn"), guild halls and
 * temples from FACTION.TXT, the three great palaces from TEXT.RSC,
 * banks after the region.  Without FALL.EXE (or of an unknown release)
 * shops and taverns are named after the town and their type.  The
 * building data of the RMB blocks is merged with the location's
 * building list of MAPS.BSA as RMBLayout.GetLocationBuildingData does.
 */

/**
 * lf_building_directory_make_key:
 * @block_x: block column
 * @block_y: block row
 * @record: building subrecord index
 *
 * Daggerfall Unity's BuildingDirectory.MakeBuildingKey: (@block_x << 16)
 * + (@block_y << 8) + @record.
 *
 * Returns: the packed key
 */
gint
lf_building_directory_make_key(
	guint block_x,
	guint block_y,
	guint record
);

/**
 * lf_building_directory_split_key:
 * @key: a packed key
 * @block_x: (out) (optional): the block column
 * @block_y: (out) (optional): the block row
 * @record: (out) (optional): the subrecord index
 *
 * The inverse of lf_building_directory_make_key().
 */
void
lf_building_directory_split_key(
	gint   key,
	guint *block_x,
	guint *block_y,
	guint *record
);

/**
 * lf_building_directory_get_hours:
 * @building_type: a building type
 * @open_hour: (out) (optional): the hour the doors open (0 .. 23)
 * @close_hour: (out) (optional): the hour they close (0 .. 24)
 *
 * PlayerActivate's openHours / closeHours of a type
 * (data/tables/buildings.yaml): the doors are open from @open_hour up
 * to, not including, @close_hour (25: all day).  General stores open
 * 06 .. 23, most shops 09 or 10 .. 18 to 21, banks 08 .. 15, guild
 * halls 11 .. 23, taverns and temples always, palaces 10 .. 16, the
 * first residence type never, the other house types 06 .. 18.
 *
 * Returns: %TRUE when the type opens at all
 */
gboolean
lf_building_directory_get_hours(
	LfBuildingType  building_type,
	gint           *open_hour,
	gint           *close_hour
);

/**
 * lf_building_directory_new:
 *
 * Returns: (transfer full): a directory without a town
 */
LfBuildingDirectory *
lf_building_directory_new(void);

/**
 * lf_building_directory_set_location:
 * @self: an #LfBuildingDirectory
 * @location: (nullable): the town, %NULL for none (wilderness, a
 *   location without RMB blocks)
 * @blocks: (nullable): BLOCKS.BSA, needed with a @location
 * @factions: (nullable): the faction table (owners, guild and temple
 *   names)
 * @error: return location for a #GError
 *
 * Collects the location's buildings and generates their names.  The
 * same location again keeps everything (discovered buildings too).
 *
 * Returns: %TRUE on success (also for %NULL); a block that cannot be
 *   read fails with the reader's error and leaves the directory empty
 */
gboolean
lf_building_directory_set_location(
	LfBuildingDirectory  *self,
	LfLocation           *location,
	LfBlocksFile         *blocks,
	LfFactionTable       *factions,
	GError              **error
);

/**
 * lf_building_directory_get_location:
 * @self: an #LfBuildingDirectory
 *
 * Returns: (transfer none) (nullable): the town
 */
LfLocation *
lf_building_directory_get_location(LfBuildingDirectory *self);

/**
 * lf_building_directory_get_count:
 * @self: an #LfBuildingDirectory
 *
 * Returns: the number of buildings
 */
guint
lf_building_directory_get_count(LfBuildingDirectory *self);

/**
 * lf_building_directory_get_building:
 * @self: an #LfBuildingDirectory
 * @index: 0 .. lf_building_directory_get_count() - 1
 *
 * Returns: (transfer none) (nullable): the building
 */
const LfBuildingInfo *
lf_building_directory_get_building(
	LfBuildingDirectory *self,
	guint                index
);

/**
 * lf_building_directory_lookup:
 * @self: an #LfBuildingDirectory
 * @key: a packed key
 *
 * Returns: (transfer none) (nullable): the building, %NULL when the
 *   town has none with @key
 */
const LfBuildingInfo *
lf_building_directory_lookup(
	LfBuildingDirectory *self,
	gint                 key
);

/**
 * lf_building_directory_find_by_type:
 * @self: an #LfBuildingDirectory
 * @building_type: a building type
 *
 * Returns: (transfer container) (element-type LfBuildingInfo): the
 *   town's buildings of @building_type (borrowed records)
 */
GPtrArray *
lf_building_directory_find_by_type(
	LfBuildingDirectory *self,
	LfBuildingType       building_type
);

/**
 * lf_building_directory_find_by_name:
 * @self: an #LfBuildingDirectory
 * @name: a building name (case-insensitive)
 *
 * Returns: the building's key, %LF_BUILDING_KEY_NONE when none has @name
 */
gint
lf_building_directory_find_by_name(
	LfBuildingDirectory *self,
	const gchar         *name
);

/**
 * lf_building_directory_is_open:
 * @self: an #LfBuildingDirectory
 * @key: a packed key
 * @clock: the game clock
 *
 * The building's opening hours at @clock (lf_building_directory_get_hours()
 * of its type); shops close on Sun's Rest in every region.
 *
 * Returns: %TRUE while the building is open
 */
gboolean
lf_building_directory_is_open(
	LfBuildingDirectory *self,
	gint                 key,
	LfWorldTime         *clock
);

/**
 * lf_building_directory_is_door_locked:
 * @self: an #LfBuildingDirectory
 * @hooks: (nullable): the bus %LF_HOOK_BUILDING_LOCKED goes to
 * @key: a packed key
 * @clock: the game clock
 *
 * Whether the building's doors are locked now: PlayerActivate's
 * BuildingIsUnlocked (guild halls open at any hour to members whose
 * rank allows it, the thieves' and assassins' houses only to their
 * members, shops closed on Sun's Rest, the player's ship; the guild and
 * bank rules need lf_building_directory_attach()), then the
 * %LF_HOOK_BUILDING_LOCKED decision (allow opens, deny locks; fields
 * "building-key", "building-type", "building-name", "hour", "locked").
 *
 * Returns: %TRUE when the doors are locked
 */
gboolean
lf_building_directory_is_door_locked(
	LfBuildingDirectory *self,
	LfHookBus           *hooks,
	gint                 key,
	LfWorldTime         *clock
);

/**
 * lf_building_directory_mark_discovered:
 * @self: an #LfBuildingDirectory
 * @key: a packed key
 *
 * The player entered the building or learned where it is (talk, a
 * quest): its name plate shows on the town map from now on.
 */
void
lf_building_directory_mark_discovered(
	LfBuildingDirectory *self,
	gint                 key
);

/**
 * lf_building_directory_is_discovered:
 * @self: an #LfBuildingDirectory
 * @key: a packed key
 *
 * Returns: %TRUE when the building was discovered in this town
 */
gboolean
lf_building_directory_is_discovered(
	LfBuildingDirectory *self,
	gint                 key
);

/**
 * lf_building_directory_translate:
 * @self: an #LfBuildingDirectory
 * @offset: (array fixed-size=3): the floating origin's shift
 *
 * Moves the recorded positions with the world.
 */
void
lf_building_directory_translate(
	LfBuildingDirectory *self,
	const gfloat        *offset
);

/**
 * lf_building_directory_attach:
 * @self: an #LfBuildingDirectory
 * @session: the session (held weakly)
 *
 * Lets the directory follow the session: its data (FALL.EXE names,
 * NAMEGEN.DAT, TEXT.RSC; lf_building_directory_set_data()), the
 * overworld origin of the town (positions in engine space), the
 * buildings the player enters (%LF_HOOK_INTERIOR_ENTER marks them
 * discovered), the halls of the Thieves Guild and the Dark Brotherhood
 * shown to their members on arrival, and the guild and bank rules of
 * the doors.  Attaching the same session again does nothing.
 * #LfGuildManager attaches the session's directory on its first update.
 */
void
lf_building_directory_attach(
	LfBuildingDirectory *self,
	LfSession           *session
);

/**
 * lf_building_directory_set_data:
 * @self: an #LfBuildingDirectory
 * @vfs: (nullable): the data directories, %NULL to forget the data
 *
 * Reads what names are made of: the FALL.EXE name pool, NAMEGEN.DAT
 * and TEXT.RSC.  Names of a town collected before keep their names
 * until the town is set again.
 */
void
lf_building_directory_set_data(
	LfBuildingDirectory *self,
	LfVfs               *vfs
);

/**
 * lf_building_directory_set_origin:
 * @self: an #LfBuildingDirectory
 * @origin: (array fixed-size=3): the engine position of the town's
 *   origin (lf_overworld_get_pixel_scene_origin())
 *
 * Places the buildings in engine space; without an origin positions are
 * relative to the town's origin.  An attached directory sets it itself.
 */
void
lf_building_directory_set_origin(
	LfBuildingDirectory *self,
	const gfloat        *origin
);

/**
 * lf_building_directory_find_by_faction:
 * @self: an #LfBuildingDirectory
 * @faction_id: a faction id
 *
 * Daggerfall Unity's GetBuildingsOfFaction.
 *
 * Returns: (transfer container) (element-type LfBuildingInfo): the
 *   town's buildings owned by @faction_id (borrowed records)
 */
GPtrArray *
lf_building_directory_find_by_faction(
	LfBuildingDirectory *self,
	gint                 faction_id
);

/**
 * lf_building_directory_get_houses_for_sale:
 * @self: an #LfBuildingDirectory
 * @month: the game month (the offer changes monthly)
 *
 * Daggerfall Unity's GetHousesForSale: every house for sale plus random
 * ordinary houses, at most a tenth of the town's buildings and at most
 * 20, the same for a town all month.
 *
 * Returns: (transfer container) (element-type LfBuildingInfo): the
 *   houses (borrowed records)
 */
GPtrArray *
lf_building_directory_get_houses_for_sale(
	LfBuildingDirectory *self,
	gint                 month
);

/**
 * lf_building_directory_set_custom_name:
 * @self: an #LfBuildingDirectory
 * @key: a packed key of the current town
 * @name: (nullable): the name the town map and talk use (a quest
 *   place's), %NULL to drop it
 *
 * A named building is discovered.  Custom names belong to the current
 * town and are not saved (quests set them again).
 *
 * Returns: %TRUE when the town has the building
 */
gboolean
lf_building_directory_set_custom_name(
	LfBuildingDirectory *self,
	gint                 key,
	const gchar         *name
);

/**
 * lf_building_directory_get_display_name:
 * @self: an #LfBuildingDirectory
 * @key: a packed key
 *
 * The name the player sees: the custom name, the generated name, or the
 * type ("Residence").
 *
 * Returns: (transfer none) (nullable): the name, %NULL for an unknown key
 */
const gchar *
lf_building_directory_get_display_name(
	LfBuildingDirectory *self,
	gint                 key
);

/**
 * lf_building_directory_save_state:
 * @self: an #LfBuildingDirectory
 *
 * The discovered buildings of every town visited: `a{sv}` with
 * "version" (u, %LF_BUILDING_DIRECTORY_STATE_VERSION) and "discovered"
 * (`a(iai)`: location id, packed keys).
 *
 * Returns: (transfer full): the state (not floating)
 */
GVariant *
lf_building_directory_save_state(LfBuildingDirectory *self);

/**
 * lf_building_directory_restore_state:
 * @self: an #LfBuildingDirectory
 * @state: a state from lf_building_directory_save_state()
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; on error nothing is discovered
 */
gboolean
lf_building_directory_restore_state(
	LfBuildingDirectory  *self,
	GVariant             *state,
	GError              **error
);

G_END_DECLS

#endif /* LF_BUILDING_DIRECTORY_H */
