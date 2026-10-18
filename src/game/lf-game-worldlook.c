/*
 * lf-game-worldlook.c - M14 (U14.3) in the game window: the world
 * look's frame and the far plane out to the horizon ring
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The world look itself draws inside lf_overworld_draw() (its own pass
 * after the terrain and the pixel scenes); the heat haze is drawn over
 * the 3D view by lf_game_look_draw_view() (lf-game-look.c).  See
 * docs/look/world-look.org.
 */

#include "lf-game-private.h"

#include <libregnum.h>

/* the default far plane inside (lf-game.c's LF_GAME_FAR_CLIP) */
#define WORLDLOOK_FAR_CLIP (2000.0f)

LfWorldLook *
lf_game_get_world_look(LfGame *game)
{
	LfWorld *world;
	LfOverworld *overworld;

	if (game->session == NULL)
		return NULL;
	world = lf_session_get_world(game->session);
	overworld = world != NULL ? lf_world_get_overworld(world) : NULL;
	return overworld != NULL ? lf_overworld_get_world_look(overworld) : NULL;
}

void
lf_game_world_look_prepare(LfGame *game)
{
	LfWorldLook *look;
	LfWorld *world;

	look = lf_game_get_world_look(game);
	if (look == NULL)
		return;
	lf_world_look_prepare(look, game->session);

	/* the horizon ring can be switched on while outside: the far plane
	 * follows the view's reach every frame */
	world = lf_session_get_world(game->session);
	if (game->window != NULL && lf_world_get_space(world) == LF_SPACE_EXTERIOR)
		lrg_game_3d_template_set_far_clip(LRG_GAME_3D_TEMPLATE(game->window),
		                                  MAX(WORLDLOOK_FAR_CLIP,
		                                      lf_overworld_get_view_reach(lf_world_get_overworld(world))));
}
