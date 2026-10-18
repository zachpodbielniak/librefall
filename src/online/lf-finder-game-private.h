/*
 * lf-finder-game-private.h - the game's side of the group finder
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.1.  Not installed, not scanned.  Owned by the online
 * feature (lf-feature-online.c); the tests drive it with a session.
 */

#ifndef LF_FINDER_GAME_PRIVATE_H
#define LF_FINDER_GAME_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

typedef struct _LfFinderGame LfFinderGame;

/* the slash commands the group finder adds */
#define LF_FINDER_SLASH_OWNER "online-finder"

/* object data of the session: its LfFinderGame (borrowed), for lf.finder */
#define LF_FINDER_GAME_KEY "lf-finder-game"

/* the game's side of @client's finder (lf_online_finder_get_for_client()) */
LfFinderGame *
lf_finder_game_new(LfOnlineClient *client);

void
lf_finder_game_free(LfFinderGame *self);

/*
 * Once a frame after the client ran: the session's slash commands, the
 * finder's messages on the message line, and a player standing in an
 * instance that is no longer theirs is taken back outside.
 */
void
lf_finder_game_update(
	LfFinderGame *self,
	LfSession    *session
);

LfOnlineFinder *
lf_finder_game_get_finder(LfFinderGame *self);

/*
 * The room key the client reports for the space key @room: the room of
 * the player's instance when @room is that instance's dungeon (the
 * classic layout entered, a room of the group's own on the server),
 * else @room.  Returns a new string.
 */
gchar *
lf_finder_game_room_key(
	LfFinderGame *self,
	const gchar  *room
);

/*
 * Takes the player into the instance: the finder-enter hook first (a
 * consuming handler goes in itself, e.g. an M12 delve), else the
 * dungeon of the instance's map pixel.  The place the player stood is
 * where quitting the instance leads back.
 */
gboolean
lf_finder_game_enter(
	LfFinderGame  *self,
	GError       **error
);

/* starts the quest a group member shared (and tells the sharer) */
gboolean
lf_finder_game_take_quest(
	LfFinderGame  *self,
	const gchar   *quest,
	GError       **error
);

/* registers /finder on @runner (also used by the tests) */
void
lf_finder_game_register_commands(
	LfMacroRunner *runner,
	LfFinderGame  *self
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfFinderGame, lf_finder_game_free)

G_END_DECLS

#endif /* LF_FINDER_GAME_PRIVATE_H */
