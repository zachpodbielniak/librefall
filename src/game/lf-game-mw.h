/*
 * lf-game-mw.h - what the Morrowind layer shows in a running game
 * (M14 U14.4): the player's body and first-person arms, the townspeople
 * drawn as bodies, and why the layer is off
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_GAME_MW_H
#define LF_GAME_MW_H

#include <glib-object.h>
#include "lf-types.h"
#include "game/lf-game.h"
#include "mw/lf-mw-actor.h"

G_BEGIN_DECLS

/**
 * lf_game_mw_get_actor:
 * @game: an #LfGame
 * @first_person: the first-person arms rather than the body
 *
 * Returns: (transfer none) (nullable): the player's Morrowind body
 *   (morrowind.bodies) or arms (morrowind.first-person), %NULL while the
 *   layer is off or unavailable
 */
LfMwActor *
lf_game_mw_get_actor(
	LfGame   *game,
	gboolean  first_person
);

/**
 * lf_game_mw_draws_body:
 * @game: an #LfGame
 *
 * Returns: %TRUE when the third-person body is the Morrowind one (the
 *   walking sprite is not drawn then)
 */
gboolean
lf_game_mw_draws_body(LfGame *game);

/**
 * lf_game_mw_get_error:
 * @game: an #LfGame
 *
 * Returns: (transfer none) (nullable): why the layer stays classic
 *   (no install, missing skeletons), %NULL when it runs or was never
 *   asked for
 */
const gchar *
lf_game_mw_get_error(LfGame *game);

/**
 * lf_game_mw_count_npc_bodies:
 * @game: an #LfGame
 *
 * Returns: townspeople currently drawn as Morrowind bodies
 *   (morrowind.npc-bodies)
 */
guint
lf_game_mw_count_npc_bodies(LfGame *game);

G_END_DECLS

#endif /* LF_GAME_MW_H */
