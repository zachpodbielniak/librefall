/*
 * lf-party-game-private.h - the game's side of the player's online group
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.3.  Owned by the "online" feature (lf-feature-online.c):
 * the party frames on the HUD (click to target), the members' map pins,
 * the slash commands, the player's vitals and kills to the server, the
 * kill credit of the members near, the loot rules for the bodies the
 * player loots and the items the player wins.  Not installed, not
 * scanned.
 */

#ifndef LF_PARTY_GAME_PRIVATE_H
#define LF_PARTY_GAME_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

typedef struct _LfPartyGame LfPartyGame;

/* the slash commands the group adds (lf_macro_runner_register_command) */
#define LF_PARTY_SLASH_OWNER "online-party"

LfPartyGame *
lf_party_game_new(
	LfGame         *game,
	LfOnlineClient *client
);

void
lf_party_game_free(LfPartyGame *self);

/* every frame after the client's iteration: attach to the session,
 * report vitals, hand bodies to the loot rule */
void
lf_party_game_update(
	LfPartyGame *self,
	LfSession   *session
);

/* the HUD: the frames, and a click on one targets its member */
void
lf_party_game_draw(
	LfPartyGame *self,
	LfHookEvent *event
);

/* registers the slash commands on @runner (also used by the tests) */
void
lf_party_game_register_commands(
	LfMacroRunner *runner,
	LfOnlineParty *party
);

/* applies an item the server awarded the player: (transfer none) state */
gboolean
lf_party_game_receive_item(
	LfSession  *session,
	GBytes     *state,
	GError    **error
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfPartyGame, lf_party_game_free)

G_END_DECLS

#endif /* LF_PARTY_GAME_PRIVATE_H */
