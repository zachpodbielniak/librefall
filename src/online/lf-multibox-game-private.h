/*
 * lf-multibox-game-private.h - the online feature's side of multiboxing
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.4.  Owned by the "online" feature (lf-feature-online.c):
 * the broadcast link of multibox.broadcast (it outlives sessions), the
 * session's #LfMultibox with the game's input map, the options.  Not
 * installed, not scanned.
 */

#ifndef LF_MULTIBOX_GAME_PRIVATE_H
#define LF_MULTIBOX_GAME_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

typedef struct _LfMultiboxGame LfMultiboxGame;

LfMultiboxGame *
lf_multibox_game_new(
	LfGame         *game,
	LfOnlineClient *client
);

void
lf_multibox_game_free(LfMultiboxGame *self);

/* every frame after the client's iteration */
void
lf_multibox_game_update(
	LfMultiboxGame *self,
	LfSession      *session
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMultiboxGame, lf_multibox_game_free)

G_END_DECLS

#endif /* LF_MULTIBOX_GAME_PRIVATE_H */
