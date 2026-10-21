/*
 * lf-video-state.c - plays cinematics in the game window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U4.8 (m4-video).  A full-screen LrgGameState around an
 * LfVideoSequence: every update plays the sequence on, keeps the sound
 * stream fed and skips the current cinematic on any key or mouse click
 * (Daggerfall Unity's DaggerfallVidPlayerWindow "end on any key", MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop).  When the last
 * one ended it calls the owner's done callback once; that callback
 * usually replaces the state (LfFrontEnd's intro -> title).  Drawing is
 * done by the owner's 2D pass through lf_video_state_draw_ui().  See
 * docs/media/video.org.
 */

#include "game/states/lf-states-private.h"
#include "media/lf-video-player-private.h"

/*
 * the longest step one update plays: a hitch (the window opening, a
 * stall) must not jump over half a cinematic
 */
#define LF_VIDEO_STATE_MAX_STEP (0.1)

#define LF_TYPE_VIDEO_STATE (lf_video_state_get_type())
G_DECLARE_FINAL_TYPE(LfVideoState, lf_video_state, LF, VIDEO_STATE, LrgGameState)

struct _LfVideoState {
	LrgGameState      parent_instance;

	LfGame           *game;       /* borrowed: the game owns its states */
	LfVideoSequence  *sequence;
	LfVideoStateDone  done;
	gpointer          user_data;
	gboolean          done_called;
};

G_DEFINE_FINAL_TYPE(LfVideoState, lf_video_state, LRG_TYPE_GAME_STATE)

/* forgets the keys and clicks queued before or during a cinematic */
static void
drain_input(void)
{
	while (grl_input_get_key_pressed() != 0)
		;
}

/* TRUE when the player pressed any key or mouse button this frame */
static gboolean
skip_requested(void)
{
	gboolean pressed;

	pressed = FALSE;
	/* every queued key counts once: one press skips one cinematic */
	while (grl_input_get_key_pressed() != 0)
		pressed = TRUE;
	if (grl_input_is_mouse_button_pressed(GRL_MOUSE_BUTTON_LEFT) ||
	    grl_input_is_mouse_button_pressed(GRL_MOUSE_BUTTON_RIGHT))
		pressed = TRUE;
	return pressed;
}

/* audio.sfx-volume x audio.master-volume, the volume DFU uses for VIDs */
static gfloat
video_volume(LfVideoState *self)
{
	gdouble master;
	gdouble sfx;

	if (self->game == NULL || self->game->config == NULL)
		return 1.0f;
	g_object_get(self->game->config,
	             "audio-master-volume", &master,
	             "audio-sfx-volume", &sfx,
	             NULL);
	return (gfloat)(master * sfx);
}

/* audio.enabled off (--no-sound): the stream is never opened */
static gboolean
video_sound(LfVideoState *self)
{
	gboolean enabled;

	if (self->game == NULL || self->game->config == NULL)
		return TRUE;
	enabled = TRUE;
	g_object_get(self->game->config, "audio-enabled", &enabled, NULL);
	return enabled;
}

static void
lf_video_state_enter(LrgGameState *state)
{
	(void)state;

	/* the key that led here (a menu choice) does not skip the first */
	drain_input();
}

static void
lf_video_state_exit(LrgGameState *state)
{
	LfVideoState *self;

	/* the window's context still exists: drop the texture and stream */
	self = LF_VIDEO_STATE(state);
	lf_video_sequence_release_gpu(self->sequence);
}

static void
lf_video_state_update(
	LrgGameState *state,
	gdouble       delta
){
	LfVideoState *self;
	LfVideoPlayer *player;
	gdouble step;

	self = LF_VIDEO_STATE(state);
	if (self->done_called)
		return;

	/* 1. any key or click ends the cinematic on screen */
	if (skip_requested())
		lf_video_sequence_skip(self->sequence);

	/* 2. play on (opening the next file when one ended) */
	step = CLAMP(delta, 0.0, LF_VIDEO_STATE_MAX_STEP);
	lf_video_sequence_advance(self->sequence, step);

	/* 3. the sound follows the picture */
	player = lf_video_sequence_get_current(self->sequence);
	if (player != NULL && video_sound(self))
		lf_video_player_update_audio(player, video_volume(self));

	/* 4. the end: tell the owner once; it may replace this state, so
	 * keep a reference across the call */
	if (lf_video_sequence_is_finished(self->sequence)) {
		g_object_ref(self);
		self->done_called = TRUE;
		if (self->done != NULL)
			self->done(self->game, lf_video_sequence_was_skipped(self->sequence),
			           self->user_data);
		g_object_unref(self);
	}
}

static void
lf_video_state_dispose(GObject *object)
{
	LfVideoState *self;

	self = LF_VIDEO_STATE(object);
	g_clear_object(&self->sequence);

	G_OBJECT_CLASS(lf_video_state_parent_class)->dispose(object);
}

static void
lf_video_state_class_init(LfVideoStateClass *klass)
{
	LrgGameStateClass *state_class;

	G_OBJECT_CLASS(klass)->dispose = lf_video_state_dispose;

	/* the 3D pass draws nothing: lf_video_state_draw_ui() is the screen */
	state_class = LRG_GAME_STATE_CLASS(klass);
	state_class->enter = lf_video_state_enter;
	state_class->exit = lf_video_state_exit;
	state_class->update = lf_video_state_update;
	state_class->draw = lf_game_state_noop;
}

static void
lf_video_state_init(LfVideoState *self)
{
	self->game = NULL;
	self->sequence = NULL;
	self->done = NULL;
	self->user_data = NULL;
	self->done_called = FALSE;
}

LrgGameState *
lf_video_state_new(
	LfGame              *game,
	const gchar * const *names,
	LfVideoStateDone     done,
	gpointer             user_data
){
	LfVideoState *self;
	LfVfs *vfs;

	g_return_val_if_fail(LF_IS_GAME(game), NULL);
	g_return_val_if_fail(names != NULL, NULL);

	/* a presented session reads its own data files; without one the
	 * sequence finds nothing and ends on its first update */
	vfs = game->session != NULL ? lf_session_get_vfs(game->session) : NULL;

	self = (LfVideoState *)g_object_new(LF_TYPE_VIDEO_STATE, NULL);
	self->game = game;
	self->sequence = lf_video_sequence_new(vfs, game->hooks, names);
	self->done = done;
	self->user_data = user_data;
	return LRG_GAME_STATE(self);
}

void
lf_video_state_draw_ui(
	LrgGameState *state,
	gint          width,
	gint          height
){
	LfVideoState *self;
	LfVideoPlayer *player;
	GrlColor black;

	g_return_if_fail(LF_IS_VIDEO_STATE(state));

	self = LF_VIDEO_STATE(state);
	player = lf_video_sequence_get_current(self->sequence);
	if (player != NULL) {
		gfloat scale;

		/* the UI's scale (whole in the classic skin), so the intro and
		 * the title art that follows it are the same size */
		scale = 0.0f;
		if (self->game->ui != NULL && lf_ui_manager_get_skin(self->game->ui) != NULL) {
			gfloat canvas_width;
			gfloat canvas_height;

			lf_ui_skin_get_canvas(lf_ui_manager_get_skin(self->game->ui), width, height,
			                      &canvas_width, &canvas_height, &scale);
		}
		lf_video_player_draw_scaled(player, width, height, scale);
		return;
	}

	/* between files and after the last one: a black screen */
	black.r = black.g = black.b = 0;
	black.a = 255;
	grl_draw_rectangle(0, 0, width, height, &black);
}
