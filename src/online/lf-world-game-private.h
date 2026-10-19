/*
 * lf-world-game-private.h - the game's side of the shared world
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.1.  Owned by the online feature, like LfPartyGame.  Not
 * installed, not scanned.
 */

#ifndef LF_WORLD_GAME_PRIVATE_H
#define LF_WORLD_GAME_PRIVATE_H

#include "librefall.h"
#include "online/lf-finder-game-private.h"

G_BEGIN_DECLS

typedef struct _LfWorldGame LfWorldGame;

/* the slash commands the shared world adds */
#define LF_WORLD_SLASH_OWNER "online-world"

LfWorldGame *
lf_world_game_new(LfOnlineClient *client);

void
lf_world_game_free(LfWorldGame *self);

/* the gaps unit G5: the finder's side of the game (weak; NULL for none),
 * which takes a ghost back into the instance its corpse lies in */
void
lf_world_game_set_finder(
	LfWorldGame  *self,
	LfFinderGame *finder
);

/*
 * lf_world_game_update:
 * Every frame after the client's iteration: the realm clock into the
 * session's world time; inside a server-run room the session defers to
 * the server: its own foes leave and puppets stand where the server's
 * foes are (their blows and the player's blows on them go to the
 * server), doors follow the server's and the player's door use is sent
 * to it, its own containers leave (loot is the server's: /loot, /take).
 */
void
lf_world_game_update(
	LfWorldGame *self,
	LfSession   *session
);

/* whether the session defers to the server now */
gboolean
lf_world_game_is_deferring(LfWorldGame *self);

/* G2: how many of the realm's people (LF_ONLINE_ENTITY_NPC) or props
 * (LF_ONLINE_ENTITY_PROP) stand in the session now */
guint
lf_world_game_get_figure_count(
	LfWorldGame        *self,
	LfOnlineEntityKind  kind
);

/* the puppet of a replicated foe, or NULL */
LfEnemy *
lf_world_game_get_puppet(
	LfWorldGame *self,
	guint64      entity
);

/* whether a fast journey waits for the realm (U17.1 online waits) */
gboolean
lf_world_game_is_travelling(LfWorldGame *self);

/*
 * the save slot the last cloud save fetched was written to (owned by
 * @self), NULL before one
 */
const gchar *
lf_world_game_get_last_download(LfWorldGame *self);

/*
 * lf_world_game_store_download:
 * Writes a fetched cloud save into @directory under @slot, or under the
 * first free "<slot>-cloud", "<slot>-cloud-2", ... when @slot exists: a
 * local save is never overwritten.  Returns the slot written (owned by
 * the caller) or NULL with LF_ERROR_IO.
 */
gchar *
lf_world_game_store_download(
	const gchar  *directory,
	const gchar  *slot,
	GBytes       *file,
	GError      **error
);

/* registers the slash commands on @runner (also used by the tests) */
void
lf_world_game_register_commands(
	LfMacroRunner *runner,
	LfOnlineWorld *world
);

/*
 * LF_ONLINE_REALM_ROOM_KEY:
 * The gaps unit: object data on the LfOnlineClient, TRUE while the
 * session defers to a realm-run room (the realm decides its outcomes,
 * so the client asks no rule there; lf-online-client.c).
 */
#define LF_ONLINE_REALM_ROOM_KEY "lf-online-realm-room"

/*
 * lf_world_game_find_body:
 * The gaps unit (U16.4; reusable by targeting): the session's body of
 * the realm's foe @entity (its replicated entity id, M17) while the
 * session defers to a realm-run room: the puppet standing for it, NULL
 * when there is none (another room, not replicated yet, slain).
 */
LfEntity *
lf_world_game_find_body(
	LfSession *session,
	guint64    entity
);

/*
 * lf_world_game_find_entity:
 * The reverse of lf_world_game_find_body(): the realm's entity id of a
 * puppet @body, 0 for anything else (the session's own entities, or no
 * realm-run room).
 */
guint64
lf_world_game_find_entity(
	LfSession *session,
	LfEntity  *body
);

/*
 * lf_world_game_run_command:
 * Runs one of the world's slash commands (/realm, /renown, ...) as its
 * registered handler would: the gaps unit, for "/realm import|rest" and
 * a bare "/realm", which the presence's realm chat channel (registered
 * first under the same name) hands over.
 */
gboolean
lf_world_game_run_command(
	LfMacroRunner  *runner,
	LfOnlineWorld  *world,
	const gchar    *command,
	const gchar    *argument,
	GError        **error
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfWorldGame, lf_world_game_free)

/* --- M19 (U19.4): the realm's big content (lf-content-game.c) --- */

/*
 * lf_content_game_event:
 * One %LF_WORLD_EVENT_CONTENT event: @board (id -> template id, may be
 * NULL) collects the shared quests of the region being polled.
 */
void
lf_content_game_event(
	LfSession   *session,
	GHashTable  *board,
	const gchar *name,
	const gchar *text,
	gint         number
);

/* the region the player stands in, -1 when unknown */
gint
lf_content_game_region(LfSession *session);

/* the ids of the board's quests a kill (@mobile) or a pick-up (@group,
 * @index) fits (free the array) */
GPtrArray *
lf_content_game_matching_quests(
	GHashTable  *board,
	gboolean     kill,
	gint         mobile,
	gint         group,
	gint         index
);

G_END_DECLS

#endif /* LF_WORLD_GAME_PRIVATE_H */
