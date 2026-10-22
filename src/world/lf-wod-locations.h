/*
 * lf-wod-locations.h - World of Daggerfall's locations in the streamed overworld
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * World of Daggerfall places about 330 000 locations (camps, forts,
 * towers, ruins, shrines, farms, docks, bridges, rocks and mountains)
 * through the Location Loader mod: location prefabs (XML text assets,
 * "<locationPrefab>") and placement lists (CSV text assets, one per
 * region and kind).  Location Loader has no licence, so nothing of its
 * code is ported: the behaviour here is re-derived from the data in the
 * player's installed bundles, World of Daggerfall's README and the
 * public descriptions of both mods.  See docs/world/wod-locations.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WOD_LOCATIONS_H
#define LF_WOD_LOCATIONS_H

#include <glib-object.h>
#include "lf-types.h"
#include "vfs/lf-vfs.h"
#include "mod/lf-dfmod.h"
#include "formats/lf-blocks-file.h"
#include "world/lf-scene.h"
#include "world/lf-transform.h"
#include "world/lf-climate.h"
#include "world/lf-terrain-sampler.h"

G_BEGIN_DECLS

/**
 * LF_WOD_LOCATIONS_MAX_DEPTH:
 *
 * How deep location prefabs may nest (an object of kind
 * %LF_WOD_OBJECT_LOCATION places another location prefab); deeper
 * objects, and prefabs that name themselves, are left out with a log
 * line.
 */
#define LF_WOD_LOCATIONS_MAX_DEPTH (4)

/**
 * LF_WOD_LOCATIONS_FLATTEN_BAND:
 *
 * Heightmap samples (terrain tiles) over which a flattened location's
 * ground blends back into the terrain around it.
 */
#define LF_WOD_LOCATIONS_FLATTEN_BAND (4)

/**
 * LfWodObjectKind:
 * @LF_WOD_OBJECT_MODEL: object type 0, a classic ARCH3D model by id
 *   (replacement models and prefabs named after the id apply)
 * @LF_WOD_OBJECT_BILLBOARD: object type 1, a flat ("archive.record")
 * @LF_WOD_OBJECT_EDITOR: object type 2, an editor marker of TEXTURE.199
 *   ("199.16" an enemy, "199.19" treasure, "199.21"/"199.22" a ladder)
 * @LF_WOD_OBJECT_LOCATION: object type 3, another location prefab
 *   placed inside this one
 * @LF_WOD_OBJECT_PREFAB: object type 4, a Unity prefab of a mounted
 *   bundle by name (World of Daggerfall's rocks and mountains, Daggerfall
 *   Expanded Textures' and the RMB Resource Pack's numbered props)
 * @LF_WOD_OBJECT_BLOCK: object type 5, a whole RMB block ("FARMAA00.RMB")
 *
 * What one object of a location prefab places.  The nicks are stable
 * names.
 */
typedef enum {
	LF_WOD_OBJECT_MODEL,
	LF_WOD_OBJECT_BILLBOARD,
	LF_WOD_OBJECT_EDITOR,
	LF_WOD_OBJECT_LOCATION,
	LF_WOD_OBJECT_PREFAB,
	LF_WOD_OBJECT_BLOCK
} LfWodObjectKind;

GType lf_wod_object_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WOD_OBJECT_KIND (lf_wod_object_kind_get_type())

/**
 * LF_WOD_OBJECT_KIND_COUNT:
 *
 * The number of #LfWodObjectKind values.
 */
#define LF_WOD_OBJECT_KIND_COUNT (6)

/**
 * LfWodPlacementKind:
 * @LF_WOD_PLACEMENT_GROUND: CSV type 0 (and any type the data does not
 *   define): a location on the ground; the terrain under its footprint
 *   is flattened and cleared of nature, and it is left out where it
 *   would overlap the map pixel's classic location
 * @LF_WOD_PLACEMENT_OVERLAPPING: CSV type 1: rocks and mountains; neither
 *   flattened nor cleared, sunk by the row's sink, left out only when
 *   its centre lies inside the classic location
 * @LF_WOD_PLACEMENT_PORT: CSV type 2: docks, placed at the sea's level
 *   and cleared of nature, kept beside a classic town
 * @LF_WOD_PLACEMENT_BRIDGE: CSV type 3: bridges, placed on the terrain
 *   at their centre and cleared of nature, kept beside a classic town
 *
 * How a placement list row sits on the terrain (re-derived from the
 * lists: see docs/world/wod-locations.org).  The nicks are stable names.
 */
typedef enum {
	LF_WOD_PLACEMENT_GROUND,
	LF_WOD_PLACEMENT_OVERLAPPING,
	LF_WOD_PLACEMENT_PORT,
	LF_WOD_PLACEMENT_BRIDGE
} LfWodPlacementKind;

GType lf_wod_placement_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WOD_PLACEMENT_KIND (lf_wod_placement_kind_get_type())

/**
 * LfWodObject:
 * @kind: what the object places
 * @object_id: the prefab editor's object id (<objectID>)
 * @name: (not nullable): the model id, "archive.record", prefab or block
 *   name as written (<name>); interned
 * @record_a: the model id (models), the archive (billboards and editor
 *   markers), else 0
 * @record_b: the record (billboards and editor markers), else 0
 * @position: Unity-space position in the prefab, metres
 * @rotation: Unity quaternion x, y, z, w (normalised; the identity
 *   when the object has none)
 * @scale: Unity scale
 * @enemy_id: <extraData>'s "EnemyId" (a mobile id), or -1
 * @team: <extraData>'s "TeamOverride", or -1
 * @ground_plane: blocks: <groundPlane>, whether the block's own ground
 *   tiles are drawn
 *
 * One <object> of a location prefab.
 */
typedef struct {
	LfWodObjectKind  kind;
	gint             object_id;
	const gchar     *name;
	gint             record_a;
	gint             record_b;
	gfloat           position[3];
	gfloat           rotation[4];
	gfloat           scale[3];
	gint             enemy_id;
	gint             team;
	gboolean         ground_plane;
} LfWodObject;

GType lf_wod_object_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WOD_OBJECT (lf_wod_object_get_type())

/**
 * lf_wod_object_copy:
 * @self: an object
 *
 * Returns: (transfer full): a copy
 */
LfWodObject *
lf_wod_object_copy(const LfWodObject *self);

/**
 * lf_wod_object_free:
 * @self: (transfer full): an object
 */
void
lf_wod_object_free(LfWodObject *self);

/**
 * LfWodPlacement:
 * @prefab: (not nullable): the location prefab's name; interned
 * @name: (not nullable): the row's own name ("WOD_BanditCamp", "Rocks");
 *   interned
 * @kind: how it sits on the terrain
 * @csv_type: the row's type as written
 * @map_x: world map pixel X (worldX)
 * @map_y: world map pixel Y (worldY)
 * @terrain_x: the location's centre on the pixel's heightmap, west to
 *   east, 0 .. 128 in terrain tiles (terrainX; 128 is the east edge)
 * @terrain_y: the centre, south to north, 0 .. 128 (terrainY)
 * @rotation: degrees about Unity's Y axis (rotYaxis; 0 when empty)
 * @scale: uniform scale of the whole location (1 when absent)
 * @sink: metres the location is lowered into the ground (0 when absent)
 * @altitude: the GIS export's altitude band, or NAN when absent;
 *   recorded, not used
 * @climate: the GIS export's climate class, or -1 when absent; recorded,
 *   not used (prefabs take the terrain's own climate)
 * @source: the placement list's file name; interned
 *
 * One row of a placement list.
 */
typedef struct {
	const gchar        *prefab;
	const gchar        *name;
	LfWodPlacementKind  kind;
	gint                csv_type;
	gint                map_x;
	gint                map_y;
	gint                terrain_x;
	gint                terrain_y;
	gfloat              rotation;
	gfloat              scale;
	gfloat              sink;
	gfloat              altitude;
	gint                climate;
	const gchar        *source;
} LfWodPlacement;

GType lf_wod_placement_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WOD_PLACEMENT (lf_wod_placement_get_type())

/**
 * lf_wod_placement_copy:
 * @self: a placement
 *
 * Returns: (transfer full): a copy
 */
LfWodPlacement *
lf_wod_placement_copy(const LfWodPlacement *self);

/**
 * lf_wod_placement_free:
 * @self: (transfer full): a placement
 */
void
lf_wod_placement_free(LfWodPlacement *self);

/**
 * LfWodStats:
 * @locations: placements instantiated
 * @overlap: placements left out over the classic location
 * @unresolved: placements whose prefab no bundle has
 * @objects: objects placed, by #LfWodObjectKind
 * @missing: models, prefabs or blocks that could not be found or read
 *   (each also logged)
 * @spawns: enemy and treasure markers recorded as scene spawns
 * @pixels: map pixels built (with at least one placement)
 * @build_ms: milliseconds spent building them
 * @worst_ms: the longest single pixel's build
 * @doors: building doors of the farms' and docks' blocks given an
 *   interior key (lf_scene_object_get_interior())
 * @road_moved: placements moved off librefall's roads
 * @road_dropped: placements left out because no nearby spot was off
 *   the roads
 * @docks_moved: docks standing elsewhere than the lists put them: out of
 *   their town to its edge, or to the nearest coast (their ground was too
 *   high over the sea for a harbour)
 *
 * What lf_wod_locations_instantiate() did; the counts add up over calls.
 */
typedef struct {
	guint locations;
	guint overlap;
	guint unresolved;
	guint objects[LF_WOD_OBJECT_KIND_COUNT];
	guint missing;
	guint spawns;
	guint pixels;
	gdouble build_ms;
	gdouble worst_ms;
	guint doors;
	guint road_moved;
	guint road_dropped;
	guint docks_moved;
} LfWodStats;

#define LF_TYPE_WOD_LOCATIONS (lf_wod_locations_get_type())

G_DECLARE_FINAL_TYPE(LfWodLocations, lf_wod_locations, LF, WOD_LOCATIONS, GObject)

/**
 * LfWodLocations:
 *
 * The location prefabs and placement lists of the mounted bundles,
 * indexed by world map pixel.  Filled once (lf_wod_locations_load_dfmod()
 * or the add functions); the first query sorts the index, after which
 * the object is read-only and may be read from any thread (the terrain
 * workers flatten with it).  lf_wod_locations_instantiate() adds a map
 * pixel's locations to that pixel's scene, so they stream in and out
 * with it.
 */

/**
 * lf_wod_locations_new:
 *
 * Returns: (transfer full): an empty index
 */
LfWodLocations *
lf_wod_locations_new(void);

/**
 * lf_wod_locations_add_prefab:
 * @self: an #LfWodLocations
 * @name: the prefab's name (its file name without ".txt"), any case
 * @xml: the "<locationPrefab>" document
 * @length: bytes of @xml, or -1 when NUL-terminated
 * @error: return location for a #GError
 *
 * Reads one location prefab: <width> and <height> (its footprint in
 * terrain tiles) and every <object> (<type>, <objectID>, <name>,
 * <posX..Z>, <scaleX..Z>, <rotW..Z>, <extraData>, <groundPlane>).  An
 * object without a type, with a type outside 0 .. 5, with a name its
 * type cannot use or with a number that does not read is left out with
 * a debug line; unknown elements are ignored.  A later prefab of the
 * same name replaces the earlier one (the bundle that wins last).
 *
 * Fails with %LF_ERROR_INVALID_DATA when the document does not parse or
 * is not a location prefab; @self is then unchanged.
 *
 * Returns: %TRUE when the prefab was added
 */
gboolean
lf_wod_locations_add_prefab(
	LfWodLocations  *self,
	const gchar     *name,
	const gchar     *xml,
	gssize           length,
	GError         **error
);

/**
 * lf_wod_locations_add_placements:
 * @self: an #LfWodLocations
 * @source: the list's file name, for the logs
 * @csv: the comma separated list, with its header line
 * @length: bytes of @csv, or -1 when NUL-terminated
 * @out_rows: (out) (optional): rows added
 * @error: return location for a #GError
 *
 * Reads one placement list.  Columns are found by the header's names
 * (the lists come in five layouts); name, type, prefab, worldX, worldY,
 * terrainX and terrainY are required, rotYaxis, scale, sink, climate and
 * altitude are read when present.  A row whose required fields are
 * missing or out of range (map pixel outside 1000 x 500, terrain tile
 * outside 0 .. 128, a scale that is not positive) is skipped with a
 * debug line and counted (lf_wod_locations_get_skipped_count()).
 *
 * Fails with %LF_ERROR_INVALID_DATA when the header lacks a required
 * column; @self is then unchanged.
 *
 * Returns: %TRUE when the list was read
 */
gboolean
lf_wod_locations_add_placements(
	LfWodLocations  *self,
	const gchar     *source,
	const gchar     *csv,
	gssize           length,
	guint           *out_rows,
	GError         **error
);

/**
 * lf_wod_locations_load_dfmod:
 * @self: an #LfWodLocations
 * @mod: a mounted bundle
 * @error: return location for a #GError
 *
 * Adds the bundle's location prefabs (text assets exposed as "*.txt"
 * that are "<locationPrefab>" documents) and placement lists (text
 * assets exposed as "*.csv" whose header names the location columns).
 * A text asset that does not read or parse is logged and skipped; the
 * bundle's other assets are not touched.
 *
 * Returns: the number of prefabs and lists read from @mod
 */
guint
lf_wod_locations_load_dfmod(
	LfWodLocations  *self,
	LfDfmod         *mod,
	GError         **error
);

/**
 * lf_wod_locations_get_for_vfs:
 * @vfs: the game's VFS
 *
 * The index of every .dfmod bundle mounted on @vfs (lf_vfs_get_sources(),
 * the bundle that wins last so its prefabs replace the others'), built
 * the first time it is asked for and cached on @vfs until the overlay
 * stack changes.  Logs one line with the counts and the time taken.
 *
 * Returns: (transfer none) (nullable): the index, or %NULL when no
 *   mounted bundle has location data
 */
LfWodLocations *
lf_wod_locations_get_for_vfs(LfVfs *vfs);

/**
 * lf_wod_locations_get_prefab_count:
 * @self: an #LfWodLocations
 *
 * Returns: location prefabs known
 */
guint
lf_wod_locations_get_prefab_count(LfWodLocations *self);

/**
 * lf_wod_locations_get_placement_count:
 * @self: an #LfWodLocations
 *
 * Returns: placement rows indexed
 */
guint
lf_wod_locations_get_placement_count(LfWodLocations *self);

/**
 * lf_wod_locations_get_list_count:
 * @self: an #LfWodLocations
 *
 * Returns: placement lists read
 */
guint
lf_wod_locations_get_list_count(LfWodLocations *self);

/**
 * lf_wod_locations_get_skipped_count:
 * @self: an #LfWodLocations
 *
 * Returns: placement rows skipped because they did not read
 */
guint
lf_wod_locations_get_skipped_count(LfWodLocations *self);

/**
 * lf_wod_locations_get_unresolved_count:
 * @self: an #LfWodLocations
 *
 * Returns: indexed placements whose prefab no list's bundle has
 */
guint
lf_wod_locations_get_unresolved_count(LfWodLocations *self);

/**
 * lf_wod_locations_get_pixel_count:
 * @self: an #LfWodLocations
 *
 * Returns: map pixels with at least one placement
 */
guint
lf_wod_locations_get_pixel_count(LfWodLocations *self);

/**
 * lf_wod_locations_get_object_count:
 * @self: an #LfWodLocations
 * @kind: an object kind
 *
 * Returns: objects of @kind over every prefab
 */
guint
lf_wod_locations_get_object_count(
	LfWodLocations  *self,
	LfWodObjectKind  kind
);

/**
 * lf_wod_locations_get_skipped_object_count:
 * @self: an #LfWodLocations
 *
 * Returns: prefab objects left out because they did not read
 */
guint
lf_wod_locations_get_skipped_object_count(LfWodLocations *self);

/**
 * lf_wod_locations_get_prefab:
 * @self: an #LfWodLocations
 * @name: a prefab name, any case
 * @out_width: (out) (optional): footprint width in terrain tiles
 * @out_height: (out) (optional): footprint height in terrain tiles
 * @out_n_objects: (out): how many objects the array holds
 *
 * Returns: (transfer none) (array length=out_n_objects) (nullable): the
 *   prefab's objects, or %NULL when there is no such prefab
 */
const LfWodObject *
lf_wod_locations_get_prefab(
	LfWodLocations *self,
	const gchar    *name,
	gint           *out_width,
	gint           *out_height,
	guint          *out_n_objects
);

/**
 * lf_wod_locations_get_placements:
 * @self: an #LfWodLocations
 * @map_x: world map pixel X
 * @map_y: world map pixel Y
 * @out_n: (out): how many placements the array holds
 *
 * Sorts the index on first use.
 *
 * Returns: (transfer none) (array length=out_n) (nullable): the
 *   placements of that map pixel in list order, %NULL when there are none
 */
const LfWodPlacement *
lf_wod_locations_get_placements(
	LfWodLocations *self,
	gint            map_x,
	gint            map_y,
	guint          *out_n
);

/**
 * lf_wod_locations_get_all_placements:
 * @self: an #LfWodLocations
 * @out_n: (out): how many placements the array holds
 *
 * Sorts the index on first use.
 *
 * Returns: (transfer none) (array length=out_n) (nullable): every
 *   placement, sorted by map pixel (Y, then X), rows of one pixel in
 *   list order
 */
const LfWodPlacement *
lf_wod_locations_get_all_placements(
	LfWodLocations *self,
	guint          *out_n
);

/**
 * lf_wod_locations_list_prefabs:
 * @self: an #LfWodLocations
 *
 * Returns: (transfer full) (array zero-terminated=1): the location
 *   prefabs' names as given, sorted
 */
gchar **
lf_wod_locations_list_prefabs(LfWodLocations *self);

/**
 * lf_wod_locations_placement_matrix:
 * @placement: a placement
 * @ground: the height the location's origin sits at before the sink,
 *   engine units in the map pixel's frame
 * @out_unity: (out caller-allocates): the location's Unity-space matrix
 *   in the map pixel's frame (origin at the pixel's south-west corner,
 *   Z north)
 *
 * T(terrain_x * tile, @ground - sink, terrain_y * tile) * Ry(rotation) *
 * S(scale): a prefab object's own TRS goes on the right.
 * lf_transform_from_unity() turns the product into engine space.
 */
void
lf_wod_locations_placement_matrix(
	const LfWodPlacement *placement,
	gfloat                ground,
	LfTransform          *out_unity
);

/**
 * lf_wod_locations_get_ground:
 * @self: an #LfWodLocations
 * @placement: a placement of the pixel @sample is
 * @sample: the map pixel's terrain sample (flattened already)
 *
 * The height (engine units, the pixel's frame) a placement's origin
 * sits at before its sink: the sea's level for ports, else the terrain
 * at the location's centre.
 *
 * Returns: the height
 */
gfloat
lf_wod_locations_get_ground(
	LfWodLocations       *self,
	const LfWodPlacement *placement,
	LfTerrainSample      *sample
);

/**
 * lf_wod_locations_instantiate:
 * @self: an #LfWodLocations
 * @scene: the map pixel's scene
 * @sample: the map pixel's terrain sample
 * @blocks: (nullable): BLOCKS.BSA with the world data, for RMB block
 *   objects (left out without it)
 * @season: the season the textures and nature flats are drawn for
 * @anchor: (array fixed-size=3): the scene's origin relative to the map
 *   pixel's origin, engine units (lf_overworld_get_pixel_scene_origin())
 * @stats: (inout) (optional): counts to add to
 *
 * Adds every placement of the sample's map pixel to @scene: models and
 * prefabs to its static batch and collision, flats, lights, editor
 * markers as spawns and ladder markers, nested prefabs and RMB blocks
 * (decorative: no doors).  Placements over the classic location are
 * left out (see #LfWodPlacementKind).  A model, prefab or block that is
 * missing or does not read is logged and left out; the pixel is never
 * lost over it.
 *
 * Returns: the number of placements added
 */
guint
lf_wod_locations_instantiate(
	LfWodLocations  *self,
	LfScene         *scene,
	LfTerrainSample *sample,
	LfBlocksFile    *blocks,
	LfClimateSeason  season,
	const gfloat    *anchor,
	LfWodStats      *stats
);

/**
 * LF_WOD_INTERIOR_PREFIX:
 *
 * The custom interior prefix (lf_world_enter_custom_interior()) of the
 * buildings in World of Daggerfall's farms and docks.
 */
#define LF_WOD_INTERIOR_PREFIX "wod"

/**
 * lf_wod_locations_make_interior_key:
 * @map_x: the map pixel the block stands in
 * @map_y: its Y
 * @placement: the placement's index in the pixel's list
 * @object: the block's object index in the location prefab (its nesting
 *   depth in the upper 16 bits)
 * @block: the RMB block's name (no ':')
 * @record: the building record
 *
 * The custom interior key of a World of Daggerfall building:
 * "wod:X,Y:P.O:BLOCK:R".  The same pack data gives the same keys, so
 * saves and scripts can name a building; entering needs only the block
 * and the record.
 *
 * Returns: (transfer full) (nullable): the key, %NULL for a bad block name
 */
gchar *
lf_wod_locations_make_interior_key(
	gint         map_x,
	gint         map_y,
	guint        placement,
	guint        object,
	const gchar *block,
	guint        record
);

/**
 * lf_wod_locations_parse_interior_key:
 * @key: a key of lf_wod_locations_make_interior_key()
 * @map_x: (out) (optional): the map pixel
 * @map_y: (out) (optional): its Y
 * @placement: (out) (optional): the placement index
 * @object: (out) (optional): the object index
 * @block: (out) (optional) (transfer full): the block name
 * @record: (out) (optional): the building record
 *
 * Returns: %TRUE when @key is one (a pixel on the map, numbers that
 *   read, a block name)
 */
gboolean
lf_wod_locations_parse_interior_key(
	const gchar  *key,
	gint         *map_x,
	gint         *map_y,
	guint        *placement,
	guint        *object,
	gchar       **block,
	guint        *record
);

/**
 * lf_terrain_sampler_set_wod_locations:
 * @self: an #LfTerrainSampler
 * @locations: (nullable): the index, or %NULL for none
 *
 * Samples taken from now on have the ground under World of Daggerfall's
 * standing ground locations flattened (lf_wod_locations_instantiate()
 * builds them on it).  Sorts @locations first, so worker threads only
 * read it.
 */
void
lf_terrain_sampler_set_wod_locations(
	LfTerrainSampler *self,
	LfWodLocations   *locations
);

G_END_DECLS

#endif /* LF_WOD_LOCATIONS_H */
