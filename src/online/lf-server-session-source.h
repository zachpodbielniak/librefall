/*
 * lf-server-session-source.h - room plans built by a headless session
 * on the server's own game data (M17, U17.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.1.  #LfServerSessionSource is the #LfServerRoomSource of
 * a server with its own ARENA2 install (the server's "arena2" key): a
 * headless #LfSession enters the room's space through the normal
 * transitions (lf_world_restore_state()), exactly as a player's game
 * would build it, and reads what stands there: the living enemies (name,
 * mobile id, level, health, Daggerfall's damage and armor, their gold
 * and items), the action doors (load id, open, locked) and the loot
 * containers.  Object ids are the scene load ids, so a client's own
 * build of the same space names the same objects.  See
 * docs/online/world.org, "Room plans".  It is also the realm's
 * #LfServerCraftingWorld (M18): a dungeon's gather spots, an interior's
 * building type (docs/online/crafting.org, "Where").
 *
 * M18: it is also an #LfServerEstateAuthority: the buildings players
 * claim are checked against the towns its session builds
 * (docs/online/estate.org, "The authority").
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_SESSION_SOURCE_H
#define LF_SERVER_SESSION_SOURCE_H

#include <glib-object.h>

#include "lf-types.h"
#include "online/lf-server-room-source.h"

G_BEGIN_DECLS

#define LF_TYPE_SERVER_SESSION_SOURCE (lf_server_session_source_get_type())
G_DECLARE_FINAL_TYPE(LfServerSessionSource, lf_server_session_source, LF, SERVER_SESSION_SOURCE,
                     GObject)

/**
 * lf_server_session_source_new:
 * @session: a headless session with a player (a new game started), used
 *   by this source alone from now on
 * Builds dungeon and interior rooms; an exterior is an empty plan (the
 * overworld's foes are the encounters of each player's own game).
 * Returns: (transfer full): the source
 */
LfServerSessionSource *
lf_server_session_source_new(LfSession *session);

/**
 * lf_server_session_source_new_for_arena2:
 * @arena2: an ARENA2 directory
 * @error: return location for a #GError
 * The source of a server's own install: a headless session on @arena2
 * with the built-in configuration and a quick-start new game (no save
 * is ever written).
 * Returns: (transfer full) (nullable): the source, or %NULL with @error
 */
LfServerSessionSource *
lf_server_session_source_new_for_arena2(
	const gchar  *arena2,
	GError      **error
);

/**
 * lf_server_session_source_get_session:
 * @self: an #LfServerSessionSource
 * Returns: (transfer none): its session
 */
LfSession *
lf_server_session_source_get_session(LfServerSessionSource *self);

/**
 * lf_server_session_source_roll_item:
 * @self: an #LfServerSessionSource
 * @tier: the gear tier (#LfItemTier, uncommon .. legendary)
 * @level: the item level
 * @seed: the roll's seed
 * M19 (U19.4): one weapon or armour piece of the tier rolled by the
 * session's gear rules, as a plan's item list.
 * Returns: (transfer full) (nullable): an "a(syuay)" with the item (the
 *   floating plan form), %NULL when the session has no item templates
 */
GVariant *
lf_server_session_source_roll_item(
	LfServerSessionSource *self,
	gint                   tier,
	gint                   level,
	guint64                seed
);

/**
 * lf_server_session_source_get_maps:
 * @self: an #LfServerSessionSource
 * Returns: (transfer none) (nullable) (skip): the maps of the source's
 *   install (for the realm's region lookups)
 */
LfMapsFile *
lf_server_session_source_get_maps(LfServerSessionSource *self);

/**
 * lf_server_session_source_plan_session:
 * @session: a session in a space
 * Reads the plan of the session's current space (the living enemies,
 * the action doors, the containers).
 * Returns: (transfer full): the plan (a{sv})
 */
GVariant *
lf_server_session_source_plan_session(LfSession *session);

/**
 * lf_server_session_source_add_custom_dungeon:
 * @self: an #LfServerSessionSource
 * @key: the room's key, "dungeon:X,Y:TAG" with @dungeon's tag
 * @dungeon: the custom dungeon (a reference is kept)
 * @error: return location for a #GError
 *
 * M19 (U19.3): the room @key is built from @dungeon (an online gate's
 * Oblivion plane) until it is removed again; any other "dungeon:X,Y:TAG"
 * room plans nothing.
 *
 * Returns: %TRUE when registered; %LF_ERROR_INVALID_DATA for a key that
 *   is not the dungeon's, or the validation's error against BLOCKS.BSA
 */
gboolean
lf_server_session_source_add_custom_dungeon(
	LfServerSessionSource  *self,
	const gchar            *key,
	LfCustomDungeon        *dungeon,
	GError                **error
);

/**
 * lf_server_session_source_remove_custom_dungeon:
 * @self: an #LfServerSessionSource
 * @key: a room key of lf_server_session_source_add_custom_dungeon()
 *
 * Returns: %TRUE when it was registered
 */
gboolean
lf_server_session_source_remove_custom_dungeon(
	LfServerSessionSource *self,
	const gchar           *key
);

G_END_DECLS

#endif /* LF_SERVER_SESSION_SOURCE_H */
