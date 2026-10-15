/*
 * lf-front-end-states.c - title menu and character creation states
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0): stubs ("M4 contract stub: U4.7 implements it").
 * With no state LfGame starts a quick-start game, as M3 did.
 */

#include "game/states/lf-states-private.h"

/* M4 contract stub: U4.7 implements it */
LrgGameState *
lf_front_end_state_new(
	LfGame     *game,
	LfFrontEnd *front_end
){
	g_return_val_if_fail(LF_IS_GAME(game), NULL);
	g_return_val_if_fail(LF_IS_FRONT_END(front_end), NULL);

	return NULL;
}

/* M4 contract stub: U4.7 implements it */
void
lf_front_end_state_draw_ui(
	LfGame *game,
	gint    width,
	gint    height
){
	g_return_if_fail(LF_IS_GAME(game));

	(void)width;
	(void)height;
}
