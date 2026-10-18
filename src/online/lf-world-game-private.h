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

G_BEGIN_DECLS

typedef struct _LfWorldGame LfWorldGame;

/* the slash commands the shared world adds */
#define LF_WORLD_SLASH_OWNER "online-world"

LfWorldGame *
lf_world_game_new(LfOnlineClient *client);

void
lf_world_game_free(LfWorldGame *self);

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

/* the puppet of a replicated foe, or NULL */
LfEnemy *
lf_world_game_get_puppet(
	LfWorldGame *self,
	guint64      entity
);

/* registers the slash commands on @runner (also used by the tests) */
void
lf_world_game_register_commands(
	LfMacroRunner *runner,
	LfOnlineWorld *world
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfWorldGame, lf_world_game_free)

G_END_DECLS

#endif /* LF_WORLD_GAME_PRIVATE_H */
