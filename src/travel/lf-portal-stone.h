/*
 * lf-portal-stone.h - the Portal Stone: a stone that binds places and returns to them
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 unit U10.2, solo (a party follows in M16).  Daggerfall Online's
 * Portal Stone (portalStone.js, MIT License, Copyright (c) 2026
 * Lattymoy) is a one-use stone that opens a portal anywhere on the
 * map; librefall's is our own variation for a game that keeps its fast
 * travel: a reusable stone that holds up to %LF_PORTAL_STONE_MAX_BINDS
 * places the player bound it to under the open sky and carries the
 * player back to one of them.  It is an item with the custom
 * enchantment %LF_PORTAL_STONE_EFFECT_KEY, used from the inventory.
 * See docs/travel/portal-stone.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PORTAL_STONE_H
#define LF_PORTAL_STONE_H

#include <glib-object.h>

#include "lf-types.h"
#include "items/lf-item.h"

G_BEGIN_DECLS

/**
 * LF_PORTAL_STONE_MAX_BINDS:
 * The places one stone holds.
 */
#define LF_PORTAL_STONE_MAX_BINDS (5)

/**
 * LF_PORTAL_STONE_EFFECT_KEY:
 * The custom enchantment (and magic effect) key the stone carries.
 */
#define LF_PORTAL_STONE_EFFECT_KEY "PortalStone"

/**
 * LF_PORTAL_STONE_NAME:
 * The stone's item name.
 */
#define LF_PORTAL_STONE_NAME "Portal Stone"

#define LF_TYPE_PORTAL_STONE (lf_portal_stone_get_type())

G_DECLARE_FINAL_TYPE(LfPortalStone, lf_portal_stone, LF, PORTAL_STONE, GObject)

/**
 * LfPortalStone:
 * A session's bound places (object data of the session; saved in the
 * journey's section, %LF_JOURNEY_SAVE_SECTION).  Binding and using ask
 * the same holds: alive, outside (the open sky), no hostile foe within
 * %LF_TRAVEL_ENEMY_RANGE, no journey under way.
 */

/**
 * LfPortalStone::use-requested:
 * @stone: the #LfPortalStone
 * The player used the stone's item; the presentation offers the bound
 * places (a script may answer with lf_portal_stone_travel()).
 */

/**
 * LfPortalStone::travelled:
 * @stone: the #LfPortalStone
 * @index: the place returned to
 * The stone carried the player to a bound place.
 */

/**
 * lf_portal_stone_attach:
 * @session: a session
 * Creates the session's stone (once) and registers the stone's magic
 * effect in the session's effect registry; with `travel.portal-stone`
 * a new game's character gets the stone's item.
 * Returns: (transfer none): the stone
 */
LfPortalStone *
lf_portal_stone_attach(LfSession *session);

/**
 * lf_portal_stone_get_for_session:
 * @session: a session
 * Returns: (transfer none) (nullable): the session's stone
 */
LfPortalStone *
lf_portal_stone_get_for_session(LfSession *session);

/**
 * lf_portal_stone_get_count:
 * @self: a stone
 * Returns: the bound places
 */
guint
lf_portal_stone_get_count(LfPortalStone *self);

/**
 * lf_portal_stone_get_bind:
 * @self: a stone
 * @index: a place below lf_portal_stone_get_count()
 * @out_map_x: (out) (optional): its map pixel X
 * @out_map_y: (out) (optional): its map pixel Y
 * Returns: (transfer none) (nullable): its name, %NULL for a bad index
 */
const gchar *
lf_portal_stone_get_bind(
	LfPortalStone *self,
	guint          index,
	gint          *out_map_x,
	gint          *out_map_y
);

/**
 * lf_portal_stone_bind_here:
 * @self: a stone
 * @error: return location for a #GError
 * Binds the spot the player stands on, named after the location of its
 * map pixel (or "the wilds of" its region).
 * Returns: the place's index, or -1 with %LF_ERROR_NOT_ALLOWED (a hold,
 *   the stone full, the pixel already bound)
 */
gint
lf_portal_stone_bind_here(
	LfPortalStone  *self,
	GError        **error
);

/**
 * lf_portal_stone_unbind:
 * @self: a stone
 * @index: a place
 * Returns: %TRUE when the place was forgotten
 */
gboolean
lf_portal_stone_unbind(
	LfPortalStone *self,
	guint          index
);

/**
 * lf_portal_stone_travel:
 * @self: a stone
 * @index: a bound place
 * @error: return location for a #GError
 * Carries the player to the place's spot (lf_world_teleport_map_pixel(),
 * then the bound position on its ground); the minutes passed skip the
 * random encounters.
 * Returns: %TRUE on arrival; %LF_ERROR_NOT_FOUND for a bad index,
 *   %LF_ERROR_NOT_ALLOWED for a hold, or the world's error
 */
gboolean
lf_portal_stone_travel(
	LfPortalStone  *self,
	guint           index,
	GError        **error
);

/**
 * lf_portal_stone_check_holds:
 * @self: a stone
 * @error: return location for a #GError
 * Returns: %TRUE when the stone may be used now
 */
gboolean
lf_portal_stone_check_holds(
	LfPortalStone  *self,
	GError        **error
);

/**
 * lf_portal_stone_give:
 * @self: a stone
 * @error: return location for a #GError
 * Puts a Portal Stone item in the player's inventory unless one is
 * there already.
 * Returns: (transfer none) (nullable): the stone's item, %NULL with
 *   %LF_ERROR_NOT_FOUND without a player or item templates
 */
LfItem *
lf_portal_stone_give(
	LfPortalStone  *self,
	GError        **error
);

/**
 * lf_portal_stone_is_item:
 * @item: an item
 * Returns: %TRUE when @item is a Portal Stone
 */
gboolean
lf_portal_stone_is_item(LfItem *item);

/**
 * lf_portal_stone_clear:
 * @self: a stone
 * Forgets every bound place.
 */
void
lf_portal_stone_clear(LfPortalStone *self);

G_END_DECLS

#endif /* LF_PORTAL_STONE_H */
