/*
 * lf-footsteps.h - immersive footsteps and armour sway
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 (U14.6).  Ports the surface law and the stride and sway clocks of
 * Immersive Footsteps 1.01 by Kirk.O (MIT, ImmersiveFootstepsMain.cs and
 * ImmersiveFootstepsObject.cs) onto Daggerfall's own clips, with the
 * replacement clip families named after Better Ambience 0.1.4 by Joshua
 * Steinhauer (MIT).  See docs/audio/footsteps.org and docs/licenses.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FOOTSTEPS_H
#define LF_FOOTSTEPS_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "audio/lf-sound-library.h"
#include "rules/lf-tables.h"
#include "world/lf-scene.h"
#include "world/lf-world-time.h"
#include "items/lf-item.h"

G_BEGIN_DECLS

/**
 * LF_FOOTSTEPS_TICK:
 *
 * The fixed step of the stride and sway clocks in seconds (Unity's
 * fixed delta time, which Immersive Footsteps runs on).
 */
#define LF_FOOTSTEPS_TICK (0.02)

/**
 * LF_FOOTSTEPS_REFRESH_TICKS:
 *
 * Ticks between two looks at the worn armour (5 s).
 */
#define LF_FOOTSTEPS_REFRESH_TICKS (250)

/**
 * LfFootstepMode:
 * @LF_FOOTSTEP_MODE_CLASSIC: Daggerfall's stride: one clip pair per
 *   space, a step every 2.5 m (#LfSoundEvents)
 * @LF_FOOTSTEP_MODE_IMMERSIVE: the surface under the feet chooses the
 *   clips, armour changes them and their volume, and worn metal sways
 *   (#LfFootsteps)
 *
 * `audio.footsteps`.
 */
typedef enum {
	LF_FOOTSTEP_MODE_CLASSIC,
	LF_FOOTSTEP_MODE_IMMERSIVE
} LfFootstepMode;

GType lf_footstep_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FOOTSTEP_MODE (lf_footstep_mode_get_type())

/**
 * LfFootstepSet:
 * @LF_FOOTSTEP_SET_PATH: dirt roads and paths
 * @LF_FOOTSTEP_SET_STONE: bare stone floors
 * @LF_FOOTSTEP_SET_WOOD: boards
 * @LF_FOOTSTEP_SET_TILE: tiled floors
 * @LF_FOOTSTEP_SET_GRASS: grass and meadows
 * @LF_FOOTSTEP_SET_GRAVEL: dry dirt and gravel
 * @LF_FOOTSTEP_SET_MUD: bog and mud
 * @LF_FOOTSTEP_SET_SAND: desert sand
 * @LF_FOOTSTEP_SET_SNOW: snow
 * @LF_FOOTSTEP_SET_SHALLOW_WATER: wading at a shore
 * @LF_FOOTSTEP_SET_DEEP_WATER: water too deep to stand in
 * @LF_FOOTSTEP_SET_UNARMORED: bare feet or shoes on a hard floor
 * @LF_FOOTSTEP_SET_LEATHER: leather boots on hard ground
 * @LF_FOOTSTEP_SET_CHAIN: chain boots on hard ground
 * @LF_FOOTSTEP_SET_PLATE: plate boots on hard ground
 *
 * The clip families of the footsteps (the sets of Immersive Footsteps);
 * the nicks are the keys of `data/tables/footsteps.yaml`.
 */
typedef enum {
	LF_FOOTSTEP_SET_PATH,
	LF_FOOTSTEP_SET_STONE,
	LF_FOOTSTEP_SET_WOOD,
	LF_FOOTSTEP_SET_TILE,
	LF_FOOTSTEP_SET_GRASS,
	LF_FOOTSTEP_SET_GRAVEL,
	LF_FOOTSTEP_SET_MUD,
	LF_FOOTSTEP_SET_SAND,
	LF_FOOTSTEP_SET_SNOW,
	LF_FOOTSTEP_SET_SHALLOW_WATER,
	LF_FOOTSTEP_SET_DEEP_WATER,
	LF_FOOTSTEP_SET_UNARMORED,
	LF_FOOTSTEP_SET_LEATHER,
	LF_FOOTSTEP_SET_CHAIN,
	LF_FOOTSTEP_SET_PLATE
} LfFootstepSet;

GType lf_footstep_set_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FOOTSTEP_SET (lf_footstep_set_get_type())

/**
 * LF_FOOTSTEP_SET_COUNT:
 *
 * The number of #LfFootstepSet values.
 */
#define LF_FOOTSTEP_SET_COUNT (15)

/**
 * LfArmorWeight:
 * @LF_ARMOR_WEIGHT_NONE: nothing worn in the slot
 * @LF_ARMOR_WEIGHT_LEATHER: leather (and anything below chain)
 * @LF_ARMOR_WEIGHT_CHAIN: chain mail
 * @LF_ARMOR_WEIGHT_PLATE: iron and better plate
 *
 * The kind of armour by its material value (the ladder Immersive
 * Footsteps reads: iron or better is plate, chain is chain, else
 * leather).
 */
typedef enum {
	LF_ARMOR_WEIGHT_NONE,
	LF_ARMOR_WEIGHT_LEATHER,
	LF_ARMOR_WEIGHT_CHAIN,
	LF_ARMOR_WEIGHT_PLATE
} LfArmorWeight;

GType lf_armor_weight_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ARMOR_WEIGHT (lf_armor_weight_get_type())

/**
 * LfFloorType:
 * @LF_FLOOR_TYPE_TILE: tiles (also the default)
 * @LF_FLOOR_TYPE_STONE: stone flags
 * @LF_FLOOR_TYPE_WOOD: boards
 *
 * What a building's floor is made of (its first floor texture).
 */
typedef enum {
	LF_FLOOR_TYPE_TILE,
	LF_FLOOR_TYPE_STONE,
	LF_FLOOR_TYPE_WOOD
} LfFloorType;

GType lf_floor_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FLOOR_TYPE (lf_floor_type_get_type())

/**
 * lf_armor_weight_for_material:
 * @material: an armour material value (lf_item_get_material()), -1 none
 *
 * Returns: the weight class: %LF_ARMOR_WEIGHT_NONE for -1, plate from
 *   iron (0x0200) up, chain from chain (0x0100) up, else leather
 */
LfArmorWeight
lf_armor_weight_for_material(gint material);

/**
 * lf_armor_weight_for_item:
 * @item: (nullable): a worn item
 *
 * Returns: the weight class of @item, %LF_ARMOR_WEIGHT_NONE for %NULL
 */
LfArmorWeight
lf_armor_weight_for_item(LfItem *item);

/**
 * lf_footsteps_floor_for_texture:
 * @tables: the tables (`footsteps`)
 * @archive: a TEXTURE archive
 * @record: a record in it
 * @out_type: (out) (optional): the floor it is
 *
 * Returns: %TRUE when the texture is one of the floor tables'
 */
gboolean
lf_footsteps_floor_for_texture(
	LfTables    *tables,
	guint        archive,
	guint        record,
	LfFloorType *out_type
);

/**
 * lf_footsteps_floor_for_scene:
 * @tables: the tables
 * @scene: (nullable): a building's scene
 *
 * Immersive Footsteps' floor walk: the first texture of the scene's
 * static models (in the order they were first used) that is in a floor
 * table decides; none, or no scene, is tile.
 *
 * Returns: the floor
 */
LfFloorType
lf_footsteps_floor_for_scene(
	LfTables *tables,
	LfScene  *scene
);

/**
 * lf_footsteps_exterior_set:
 * @tables: the tables
 * @climate: the CLIMATE.PAK value of the map pixel, -1 unknown
 * @season: the season
 * @tile: the terrain tile record under the feet (0 is water)
 * @water_walking: the player walks on water
 * @boots: the boots worn
 *
 * DetermineExteriorClimateFootstep: water tiles splash (deep or, water
 * walking, shallow), paths and stone tiles sound the boots, winter
 * snow everywhere it snows (bog in snowy swamps is mud), then by
 * climate: woodlands grass with gravel dirt, mountains the same,
 * deserts sand with gravel, swamps mud with grass.
 *
 * Returns: the footstep set
 */
LfFootstepSet
lf_footsteps_exterior_set(
	LfTables       *tables,
	gint            climate,
	LfWorldSeason   season,
	guint           tile,
	gboolean        water_walking,
	LfArmorWeight   boots
);

/**
 * lf_footsteps_interior_set:
 * @floor: the building's floor
 * @boots: the boots worn
 *
 * UpdateInteriorArmorFootstepSounds: iron and chain boots sound as
 * plate and chain on every floor; otherwise wood sounds as boards, a
 * stone floor as a path in leather and bare without boots, a tiled
 * floor as tiles in leather and bare without boots.
 *
 * Returns: the footstep set
 */
LfFootstepSet
lf_footsteps_interior_set(
	LfFloorType   floor,
	LfArmorWeight boots
);

/**
 * lf_footsteps_armor_set:
 * @boots: the boots worn
 *
 * CheckToUseArmorFootsteps: the boots' own set on hard ground.
 *
 * Returns: plate, chain, leather or unarmored
 */
LfFootstepSet
lf_footsteps_armor_set(LfArmorWeight boots);

#define LF_TYPE_FOOTSTEPS (lf_footsteps_get_type())
G_DECLARE_FINAL_TYPE(LfFootsteps, lf_footsteps, LF, FOOTSTEPS, GObject)

/**
 * LfFootsteps:
 *
 * The immersive footsteps of a session (object data, attached by the
 * session).  With `audio.footsteps` immersive it owns the player's
 * stride: on every post-update it runs the stride and sway clocks at
 * %LF_FOOTSTEPS_TICK, picks the set under the feet and requests the
 * step (lf_session_play_sound(), flat) and the armour sway; #LfSoundEvents
 * then plays no classic step and lets it voice the soft landings.  With
 * `audio.armor-sway` the sway also plays under classic footsteps.
 *
 * Signals: #LfFootsteps::step (set, clip, volume) and
 * #LfFootsteps::sway (weight, clip, volume) after each request.
 */

/**
 * lf_footsteps_attach:
 * @session: an #LfSession
 *
 * Returns: (transfer none): the session's footsteps (created once)
 */
LfFootsteps *
lf_footsteps_attach(LfSession *session);

/**
 * lf_footsteps_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's footsteps
 */
LfFootsteps *
lf_footsteps_get_for_session(LfSession *session);

/**
 * lf_footsteps_set_library:
 * @self: an #LfFootsteps
 * @library: (nullable): resolves the replacement clip families
 *   (lf_sound_library_find_named_clip()); without it only Daggerfall's
 *   clips play
 */
void
lf_footsteps_set_library(
	LfFootsteps    *self,
	LfSoundLibrary *library
);

/**
 * lf_footsteps_owns_stride:
 * @self: an #LfFootsteps
 *
 * Returns: %TRUE with `audio.footsteps` immersive
 */
gboolean
lf_footsteps_owns_stride(LfFootsteps *self);

/**
 * lf_footsteps_update:
 * @self: an #LfFootsteps
 * @delta: seconds of simulation
 *
 * Runs the fixed-step clocks (at most five ticks per call, as Unity
 * bounds a catch-up).  Called on every post-update; tests may call it.
 */
void
lf_footsteps_update(
	LfFootsteps *self,
	gdouble      delta
);

/**
 * lf_footsteps_refresh:
 * @self: an #LfFootsteps
 *
 * Reads the worn armour and the place again now (the clocks do it every
 * %LF_FOOTSTEPS_REFRESH_TICKS ticks and on every space change).
 */
void
lf_footsteps_refresh(LfFootsteps *self);

/**
 * lf_footsteps_play_step:
 * @self: an #LfFootsteps
 * @volume: the request's base volume
 *
 * Requests one footstep of the current set now (a soft landing).
 *
 * Returns: the clip requested, -1 when none could be
 */
gint
lf_footsteps_play_step(
	LfFootsteps *self,
	gfloat       volume
);

/**
 * lf_footsteps_get_set:
 * @self: an #LfFootsteps
 *
 * Returns: the set under the feet as last determined
 */
LfFootstepSet
lf_footsteps_get_set(LfFootsteps *self);

/**
 * lf_footsteps_get_floor:
 * @self: an #LfFootsteps
 *
 * Returns: the building floor of the current interior (tile elsewhere)
 */
LfFloorType
lf_footsteps_get_floor(LfFootsteps *self);

/**
 * lf_footsteps_get_boots:
 * @self: an #LfFootsteps
 *
 * Returns: the boots last seen worn
 */
LfArmorWeight
lf_footsteps_get_boots(LfFootsteps *self);

/**
 * lf_footsteps_get_sway_weight:
 * @self: an #LfFootsteps
 * @weight: leather, chain or plate
 *
 * Returns: the sum of the sway weights of the slots worn in @weight
 */
guint
lf_footsteps_get_sway_weight(
	LfFootsteps   *self,
	LfArmorWeight  weight
);

/**
 * lf_footsteps_get_armor_kg:
 * @self: an #LfFootsteps
 *
 * Returns: the weight in kilograms of the armour worn
 */
gdouble
lf_footsteps_get_armor_kg(LfFootsteps *self);

/**
 * lf_footsteps_get_armor_volume:
 * @self: an #LfFootsteps
 *
 * Returns: the factor the armour's weight puts on every step (1 .. 1 +
 *   the table's boost)
 */
gfloat
lf_footsteps_get_armor_volume(LfFootsteps *self);

/**
 * lf_footsteps_get_set_clips:
 * @self: an #LfFootsteps
 * @set: a footstep set
 * @out_first: (out) (optional): its first classic clip
 * @out_second: (out) (optional): its second classic clip
 *
 * Returns: the number of replacement clips found for @set (0 without a
 *   library or any installed)
 */
guint
lf_footsteps_get_set_clips(
	LfFootsteps   *self,
	LfFootstepSet  set,
	gint          *out_first,
	gint          *out_second
);

/**
 * lf_footsteps_get_step_count:
 * @self: an #LfFootsteps
 *
 * Returns: footsteps requested so far
 */
guint
lf_footsteps_get_step_count(LfFootsteps *self);

/**
 * lf_footsteps_get_sway_count:
 * @self: an #LfFootsteps
 *
 * Returns: sway sounds requested so far
 */
guint
lf_footsteps_get_sway_count(LfFootsteps *self);

G_END_DECLS

#endif /* LF_FOOTSTEPS_H */
