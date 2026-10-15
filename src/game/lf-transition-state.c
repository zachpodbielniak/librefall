/*
 * lf-transition-state.c - the game state of a space change
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LfWorld transitions are synchronous and headless: by the time
 * LfWorld::space-changed fires the new space is built and the player
 * stands in it.  What remains is presentation, which needs the window's
 * graphics context: release the GPU data of the space left and upload
 * the new one.  LfGame switches to this state on the next frame after
 * the signal (Daggerfall Unity's FadedTransition*: smash to black,
 * transition, fade in).  The first frame only lets the dark loading
 * screen reach the window; the second uploads (which may block) and
 * returns to the world state.  The simulation does not step meanwhile.
 */

#include "lf-game-private.h"

G_DEFINE_FINAL_TYPE(LfTransitionState, lf_transition_state, LRG_TYPE_GAME_STATE)

static void
lf_transition_state_enter(LrgGameState *state)
{
	LfTransitionState *self;

	self = LF_TRANSITION_STATE(state);
	self->frames = 0;
	self->game->loading = TRUE;
	self->game->world_ready = FALSE;
}

static void
lf_transition_state_update(
	LrgGameState *state,
	gdouble       delta
){
	LfTransitionState *self;
	g_autoptr(GError) error = NULL;

	(void)delta;
	self = LF_TRANSITION_STATE(state);
	if (++self->frames < 2)
		return;

	if (!lf_game_upload_space(self->game, &error)) {
		lf_game_fail(self->game, error->message);
		return;
	}
	lf_game_show_world(self->game);
}

static void
lf_transition_state_class_init(LfTransitionStateClass *klass)
{
	LrgGameStateClass *state_class;

	/* the window's draw_ui shows the loading text; nothing in 3D */
	state_class = LRG_GAME_STATE_CLASS(klass);
	state_class->enter = lf_transition_state_enter;
	state_class->update = lf_transition_state_update;
	state_class->exit = lf_game_state_noop;
	state_class->draw = lf_game_state_noop;
}

static void
lf_transition_state_init(LfTransitionState *self)
{
	self->game = NULL;
	self->frames = 0;
}

LrgGameState *
lf_transition_state_new(LfGame *game)
{
	LfTransitionState *self;

	self = (LfTransitionState *)g_object_new(LF_TYPE_TRANSITION_STATE, NULL);
	self->game = game;
	return LRG_GAME_STATE(self);
}
