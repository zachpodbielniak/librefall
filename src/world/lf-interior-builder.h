/*
 * lf-interior-builder.h - lay out the inside of an RMB building
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_INTERIOR_BUILDER_H
#define LF_INTERIOR_BUILDER_H

#include <glib-object.h>
#include "lf-types.h"
#include "world/lf-scene.h"
#include "world/lf-location-builder.h"
#include "formats/lf-block.h"

G_BEGIN_DECLS

/**
 * LF_INTERIOR_ACTION_DOOR_MODEL:
 *
 * First model id of interior action doors.  A door record uses model
 * `9000 + door_model_index % 5`, as Daggerfall Unity does.
 */
#define LF_INTERIOR_ACTION_DOOR_MODEL (9000)

/**
 * LF_INTERIOR_PROP_OBJECT_TYPE:
 *
 * RMB model `object_type` of interior props and clutter; these are
 * placed by their lowest point instead of their origin.
 */
#define LF_INTERIOR_PROP_OBJECT_TYPE (3)

/**
 * LfBuildingType:
 * @LF_BUILDING_TYPE_ALCHEMIST: alchemist
 * @LF_BUILDING_TYPE_HOUSE_FOR_SALE: house for sale
 * @LF_BUILDING_TYPE_ARMORER: armorer
 * @LF_BUILDING_TYPE_BANK: bank
 * @LF_BUILDING_TYPE_TOWN4: town building (unused type 4)
 * @LF_BUILDING_TYPE_BOOKSELLER: bookseller
 * @LF_BUILDING_TYPE_CLOTHING_STORE: clothing store
 * @LF_BUILDING_TYPE_FURNITURE_STORE: furniture store
 * @LF_BUILDING_TYPE_GEM_STORE: gem store
 * @LF_BUILDING_TYPE_GENERAL_STORE: general store
 * @LF_BUILDING_TYPE_LIBRARY: library
 * @LF_BUILDING_TYPE_GUILD_HALL: guild hall
 * @LF_BUILDING_TYPE_PAWN_SHOP: pawn shop
 * @LF_BUILDING_TYPE_WEAPON_SMITH: weapon smith
 * @LF_BUILDING_TYPE_TEMPLE: temple
 * @LF_BUILDING_TYPE_TAVERN: tavern
 * @LF_BUILDING_TYPE_PALACE: palace
 * @LF_BUILDING_TYPE_HOUSE1: house, entry doors always locked
 * @LF_BUILDING_TYPE_HOUSE2: house, doors unlocked 06:00-18:00
 * @LF_BUILDING_TYPE_HOUSE3: house
 * @LF_BUILDING_TYPE_HOUSE4: house
 * @LF_BUILDING_TYPE_HOUSE5: house
 * @LF_BUILDING_TYPE_HOUSE6: house
 * @LF_BUILDING_TYPE_TOWN23: town building (type 23)
 * @LF_BUILDING_TYPE_SHIP: ship
 * @LF_BUILDING_TYPE_SPECIAL1: special building (0x74)
 * @LF_BUILDING_TYPE_SPECIAL2: special building (0xdf)
 * @LF_BUILDING_TYPE_SPECIAL3: special building (0xf9)
 * @LF_BUILDING_TYPE_SPECIAL4: special building (0xfa)
 *
 * The stored building type byte of #LfRmbBuildingData (Daggerfall
 * Unity `DFLocation.BuildingTypes`).  Value nicks ("tavern",
 * "guild-hall") are the names used by hook events and scripts.
 */
typedef enum {
	LF_BUILDING_TYPE_ALCHEMIST = 0,
	LF_BUILDING_TYPE_HOUSE_FOR_SALE = 1,
	LF_BUILDING_TYPE_ARMORER = 2,
	LF_BUILDING_TYPE_BANK = 3,
	LF_BUILDING_TYPE_TOWN4 = 4,
	LF_BUILDING_TYPE_BOOKSELLER = 5,
	LF_BUILDING_TYPE_CLOTHING_STORE = 6,
	LF_BUILDING_TYPE_FURNITURE_STORE = 7,
	LF_BUILDING_TYPE_GEM_STORE = 8,
	LF_BUILDING_TYPE_GENERAL_STORE = 9,
	LF_BUILDING_TYPE_LIBRARY = 10,
	LF_BUILDING_TYPE_GUILD_HALL = 11,
	LF_BUILDING_TYPE_PAWN_SHOP = 12,
	LF_BUILDING_TYPE_WEAPON_SMITH = 13,
	LF_BUILDING_TYPE_TEMPLE = 14,
	LF_BUILDING_TYPE_TAVERN = 15,
	LF_BUILDING_TYPE_PALACE = 16,
	LF_BUILDING_TYPE_HOUSE1 = 17,
	LF_BUILDING_TYPE_HOUSE2 = 18,
	LF_BUILDING_TYPE_HOUSE3 = 19,
	LF_BUILDING_TYPE_HOUSE4 = 20,
	LF_BUILDING_TYPE_HOUSE5 = 21,
	LF_BUILDING_TYPE_HOUSE6 = 22,
	LF_BUILDING_TYPE_TOWN23 = 23,
	LF_BUILDING_TYPE_SHIP = 24,
	LF_BUILDING_TYPE_SPECIAL1 = 0x74,
	LF_BUILDING_TYPE_SPECIAL2 = 0xdf,
	LF_BUILDING_TYPE_SPECIAL3 = 0xf9,
	LF_BUILDING_TYPE_SPECIAL4 = 0xfa
} LfBuildingType;

GType lf_building_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BUILDING_TYPE (lf_building_type_get_type())

/**
 * lf_interior_builder_build:
 * @scene: the scene to fill (normally a fresh one)
 * @block: the RMB block holding the building
 * @building: the building's subrecord index in @block
 * @options: (nullable): build options; only @climate and
 *   @apply_climate are used
 * @error: return location for a #GError
 *
 * Lays out a building interior as Daggerfall Unity's
 * DaggerfallInterior.DoLayout does, in the interior's own space (the
 * building origin at the scene origin):
 *
 * - interior models placed by T(position) R(-rotation / divisor) S,
 *   props (object type 3) lifted to their lowest vertex, the known bad
 *   models of a few classic blocks filtered out;
 * - every model also in the scene's collision sink (the ladder model
 *   41409 tagged %LF_COLLISION_TAG_LADDER);
 * - the door faces of those models (texture archive 74 and the dungeon
 *   door archives) as %LF_SCENE_MARKER_ENTER at each door's centre and
 *   as %LF_SCENE_OBJECT_KIND_STATIC_DOOR objects without a building key
 *   (the way out);
 * - interior flats standing on their position; editor flats (TEXTURE.199)
 *   are not drawn but become markers at the billboard centre: enter
 *   (199.8) %LF_SCENE_MARKER_START, rest (199.4) %LF_SCENE_MARKER_REST
 *   (and a start marker when the interior has no enter marker), treasure
 *   (199.19) %LF_SCENE_MARKER_TREASURE, ladder bottom/top (199.21/22);
 *   light flats (TEXTURE.210) add %LF_SCENE_MARKER_LIGHT with DFU's
 *   per-record light offset;
 * - people as static billboards (no NPC behaviour);
 * - action doors (models 9000-9004) as %LF_SCENE_OBJECT_KIND_DOOR scene
 *   objects (not in the static batch) with %LF_SCENE_MARKER_DOOR at the
 *   hinge; load id lf_scene_object_make_load_id (block name, @building,
 *   door record position);
 * - section 3 spawn points as %LF_SCENE_MARKER_SPAWN.
 *
 * Interiors swap textures for @options' climate but always for summer:
 * DFU never passes the season to interiors.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_FOUND when @building does
 *   not exist or has no interior models, or a model or texture is
 *   missing
 */
gboolean
lf_interior_builder_build(
	LfScene               *scene,
	LfRmbBlock            *block,
	guint                  building,
	const LfBuildOptions  *options,
	GError               **error
);

/**
 * lf_interior_builder_get_building_type:
 * @block: an RMB block
 * @building: a building subrecord index
 *
 * Returns: the stored building type of @building (the raw byte, which
 *   is an #LfBuildingType for shipped data), or -1 when @building is out
 *   of range
 */
gint
lf_interior_builder_get_building_type(
	LfRmbBlock *block,
	guint       building
);

G_END_DECLS

#endif /* LF_INTERIOR_BUILDER_H */
