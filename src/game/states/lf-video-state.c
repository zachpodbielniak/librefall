/*
 * lf-video-state.c - plays cinematics in the game window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0): stubs ("M4 contract stub: U4.8 implements it").
 */

#include "game/states/lf-states-private.h"

/* M4 contract stub: U4.8 implements it */
LrgGameState *
lf_video_state_new(
	LfGame              *game,
	const gchar * const *names,
	LfVideoStateDone     done,
	gpointer             user_data
){
	g_return_val_if_fail(LF_IS_GAME(game), NULL);
	g_return_val_if_fail(names != NULL, NULL);

	(void)done;
	(void)user_data;
	return NULL;
}

/* M4 contract stub: U4.8 implements it */
void
lf_video_state_draw_ui(
	LrgGameState *state,
	gint          width,
	gint          height
){
	g_return_if_fail(LRG_IS_GAME_STATE(state));

	(void)width;
	(void)height;
}
