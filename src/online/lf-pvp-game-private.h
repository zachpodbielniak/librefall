/*
 * lf-pvp-game-private.h - the game's side of player against player
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.2.  Not installed, not scanned.  Owned by the online
 * feature, like the shared world's game side (lf-world-game-private.h).
 */

#ifndef LF_PVP_GAME_PRIVATE_H
#define LF_PVP_GAME_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

typedef struct _LfPvpGame LfPvpGame;

/* the slash commands' owner (/duel, /pvp) */
#define LF_PVP_SLASH_OWNER "online-pvp"

/* object data on a rival's puppet (an LfEnemy standing for a player) */
#define LF_PVP_RIVAL_KEY "lf-pvp-rival"

/* the puppet's mobile: a warrior */
#define LF_PVP_RIVAL_MOBILE (144)

LfPvpGame *
lf_pvp_game_new(LfOnlineClient *client);

void
lf_pvp_game_free(LfPvpGame *self);

/*
 * lf_pvp_game_update:
 * Every frame after the client's iteration: the match map (entered when
 * the server names a match room, left when the match is over), the
 * rivals' puppets (other players where they may be struck: a match, the
 * wild zone, the duel), the slash commands; @ui (nullable) gets the
 * scoreboard when a match ends.
 */
void
lf_pvp_game_update(
	LfPvpGame   *self,
	LfSession   *session,
	LfUiManager *ui
);

/* the puppet of the player body @entity, NULL */
LfEnemy *
lf_pvp_game_get_rival(
	LfPvpGame *self,
	guint64    entity
);

/* the rivals standing for players now */
guint
lf_pvp_game_get_rival_count(LfPvpGame *self);

void
lf_pvp_game_register_commands(
	LfMacroRunner *runner,
	LfOnlinePvp   *pvp
);

/*
 * lf_pvp_game_build_map_block:
 * The RMB block of a match map: one building, the interior with the
 * most models among the blocks named for the map (arena: the fighters'
 * halls FIGH*, capture the flag: castles CAST*, resource control:
 * temples TEMP*, the Iliac Bay siege: palaces PALA*), else of any block,
 * without its people.  Built from the player's own BLOCKS.BSA.
 */
LfRmbBlock *
lf_pvp_game_build_map_block(
	LfBlocksFile  *blocks,
	const gchar   *map,
	GError       **error
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfPvpGame, lf_pvp_game_free)

G_END_DECLS

#endif /* LF_PVP_GAME_PRIVATE_H */
