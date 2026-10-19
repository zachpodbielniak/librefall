/*
 * lf-server-crafting-world.h - what the realm knows of its rooms' gather
 * spots and crafting stations (M18, the U18.2 seam of the integration)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 integration (U18.4) of unit U18.2.  #LfServerCrafting rolls the
 * realm's gathers and crafts; with an #LfServerCraftingWorld it also
 * checks where they happen: a gather of a placed node names the node by
 * its offset from the player, and the server finds a gather spot of the
 * player's room there, in reach of the player's authoritative position,
 * of a place the node kind grows in, not gathered since it grew back
 * (the server's own timers); a craft that needs a station is refused
 * unless the player's room is a building that holds one.
 *
 * Two worlds come with librefall: #LfServerSessionSource (the server's
 * own ARENA2: a dungeon's spots are the floors under its foes' spawn
 * points, the same ones the game places its veins on; an interior's
 * building type is the space's) and #LfServerCraftingPlaces (rooms
 * given as data: tests, mods).  See docs/online/crafting.org, "Where".
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_CRAFTING_WORLD_H
#define LF_SERVER_CRAFTING_WORLD_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_SERVER_CRAFTING_SPOT_SLACK:
 * How far (engine units) a gathered node may lie from a gather spot of
 * the room: the server's authoritative position lags the game's a little.
 */
#define LF_SERVER_CRAFTING_SPOT_SLACK (1.5)

/**
 * LF_SERVER_CRAFTING_BODY_REACH:
 * The gaps pass G1: how far (engine units) a realm body may lie from the
 * player who skins it (the game opens a realm pile within 2.9 units; the
 * server's position lags a little).
 */
#define LF_SERVER_CRAFTING_BODY_REACH (4.5)

/**
 * LF_SERVER_CRAFTING_MAX_STATIONS:
 * The most stations one room may describe or have placed (the gaps unit).
 */
#define LF_SERVER_CRAFTING_MAX_STATIONS (256)

#define LF_TYPE_SERVER_CRAFTING_WORLD (lf_server_crafting_world_get_type())
G_DECLARE_INTERFACE(LfServerCraftingWorld, lf_server_crafting_world, LF, SERVER_CRAFTING_WORLD, GObject)

/**
 * LfServerCraftingWorldInterface:
 * @parent_iface: the parent interface
 * @describe_room: what the realm knows of a room (see
 *   lf_server_crafting_world_describe_room())
 *
 * The realm's knowledge of where gathers and crafts may happen.
 */
struct _LfServerCraftingWorldInterface {
	GTypeInterface parent_iface;

	GVariant * (*describe_room) (LfServerCraftingWorld  *self,
	                             const gchar            *key,
	                             GError                **error);
};

/**
 * lf_server_crafting_world_describe_room:
 * @self: an #LfServerCraftingWorld
 * @key: a valid room key
 * @error: return location for a #GError
 *
 * A room's description, an a{sv}:
 * - "place" s: "dungeon", "exterior" or "interior" (where gather nodes
 *   grow: the professions table's places; nothing grows in an interior);
 * - "building" i: the interior's #LfBuildingType value, -1 elsewhere
 *   (stations are the buildings' that hold them);
 * - "spots" a(ddd) (optional): the gather spots in the room's frame; a
 *   room without them is not checked spot by spot (an exterior: the game
 *   places its herbs around the player);
 * - "stations" a(sddd) (optional, the gaps unit): crafting stations that
 *   stand in the room besides its building's (a mod's, placed by a
 *   script): the station's id and where it stands in the room's frame.
 *
 * Returns: (transfer full) (nullable): the description, or %NULL for a
 *   room the world does not know (without @error: the server checks
 *   nothing there, as without a world) or with @error
 */
GVariant *
lf_server_crafting_world_describe_room(
	LfServerCraftingWorld  *self,
	const gchar            *key,
	GError                **error
);

/* ------------------------------------------------------------------ */
/* LfServerCraftingPlaces                                             */

#define LF_TYPE_SERVER_CRAFTING_PLACES (lf_server_crafting_places_get_type())
G_DECLARE_FINAL_TYPE(LfServerCraftingPlaces, lf_server_crafting_places, LF, SERVER_CRAFTING_PLACES, GObject)

/**
 * lf_server_crafting_places_new:
 *
 * A crafting world of rooms given as data; other rooms are unknown.
 *
 * Returns: (transfer full): the world
 */
LfServerCraftingPlaces *
lf_server_crafting_places_new(void);

/**
 * lf_server_crafting_places_set_room:
 * @self: an #LfServerCraftingPlaces
 * @key: a valid room key
 * @description: (transfer floating) (nullable): the room's description
 *   (lf_server_crafting_world_describe_room()), %NULL to forget it
 * @error: return location for a #GError
 *
 * Returns: %TRUE when set; %FALSE with %LF_ERROR_INVALID_DATA for a bad
 *   key or description
 */
gboolean
lf_server_crafting_places_set_room(
	LfServerCraftingPlaces  *self,
	const gchar             *key,
	GVariant                *description,
	GError                 **error
);

/**
 * lf_server_crafting_description_check:
 * @description: a room description
 * @error: return location for a #GError
 *
 * Checks every field of a description (a world's answer is checked
 * before the server uses it).
 *
 * Returns: %TRUE when well formed
 */
gboolean
lf_server_crafting_description_check(
	GVariant  *description,
	GError   **error
);

G_END_DECLS

#endif /* LF_SERVER_CRAFTING_WORLD_H */
