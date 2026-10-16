/*
 * lf-front-end-states.c - the windowed state of the front end
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One LrgGameState presents every stage of an LfFrontEnd before the
 * game runs (U4.7):
 *
 * - intro: a child video state of lf_front_end_get_intro_videos()
 *   (lf_video_state_new(), U4.8) driven from this state's update; when
 *   it reports done (played, skipped, or no file could be played) the
 *   front end goes on to the title;
 * - title and chargen: the UI binding of the front end
 *   (lf_front_end_attach_ui(): the title menu, the creation windows,
 *   the options and load windows over them); this state draws the black
 *   screen under them and routes Escape (the input-action hook) to
 *   lf_front_end_handle_action().
 *
 * LfFrontEnd::game-started makes LfGame replace this state by its
 * loading state; exit() detaches the UI binding then.  The state never
 * touches the session's simulation.
 */

#include "game/states/lf-states-private.h"

#include <string.h>

#define LF_TYPE_FRONT_END_STATE (lf_front_end_state_get_type())
G_DECLARE_FINAL_TYPE(LfFrontEndState, lf_front_end_state, LF, FRONT_END_STATE, LrgGameState)

struct _LfFrontEndState {
	LrgGameState   parent_instance;

	LfGame        *game;            /* borrowed: the game outlives its states */
	LfFrontEnd    *front_end;       /* owned */
	LrgGameState  *video;           /* owned, nullable: the intro */
	gboolean       video_done;      /* the video state called done */
	gboolean       in_video;        /* inside the video state's update */
	gulong         stage_id;
	guint          action_hook;
	LfHookBus     *hooks;           /* owned while action_hook is set */
	gboolean       entered;
	gboolean       attach_failed;   /* warned once; no retries */
};

G_DEFINE_FINAL_TYPE(LfFrontEndState, lf_front_end_state, LRG_TYPE_GAME_STATE)

/* the intro's child state goes (exit, then the reference) */
static void
drop_video(LfFrontEndState *self)
{
	LrgGameState *video;

	if (self->video == NULL)
		return;
	video = g_steal_pointer(&self->video);
	lrg_game_state_exit(video);
	g_object_unref(video);
	self->video_done = FALSE;
}

/* LfVideoStateDone: deferred to the end of this state's update */
static void
on_video_done(
	LfGame   *game,
	gboolean  skipped,
	gpointer  user_data
){
	LfFrontEndState *self;

	(void)game;
	self = LF_FRONT_END_STATE(user_data);
	g_debug("front end: intro %s", skipped ? "skipped" : "finished");
	self->video_done = TRUE;
	if (!self->in_video) {
		drop_video(self);
		lf_front_end_intro_finished(self->front_end);
	}
}

/*
 * start_intro:
 * The intro's video state.  Missing or broken files end the sequence
 * early (LfVideoSequence), which then reports done; a state that cannot
 * be made at all (a programming error) falls through to the title.
 */
static void
start_intro(LfFrontEndState *self)
{
	drop_video(self);
	self->video = lf_video_state_new(self->game, lf_front_end_get_intro_videos(),
	                                 on_video_done, self);
	if (self->video == NULL) {
		g_debug("front end: no intro playback; title menu");
		lf_front_end_intro_finished(self->front_end);
		return;
	}
	lrg_game_state_enter(self->video);
}

/* LfFrontEnd::stage-changed: the intro ends with its stage */
static void
on_stage_changed(
	LfFrontEnd      *front_end,
	LfFrontEndStage  stage,
	gpointer         user_data
){
	LfFrontEndState *self;

	(void)front_end;
	self = LF_FRONT_END_STATE(user_data);
	if (stage == LF_FRONT_END_STAGE_INTRO || self->video == NULL)
		return;
	if (self->in_video)
		self->video_done = TRUE;
	else
		drop_video(self);
}

/* LF_HOOK_INPUT_ACTION: Escape and friends in the menus */
static gboolean
on_input_action(
	LfHookEvent *event,
	gpointer     user_data
){
	LfFrontEndState *self;
	const gchar *action;

	self = LF_FRONT_END_STATE(user_data);
	if (!lf_hook_event_get_boolean(event, "pressed", FALSE))
		return FALSE;
	action = lf_hook_event_get_string(event, "action");
	if (action == NULL || !lf_game_front_end_active(self->game))
		return FALSE;
	return lf_front_end_handle_action(self->front_end, action);
}

/* undoes enter(): signals, the hook, the UI binding, the video */
static void
leave(LfFrontEndState *self)
{
	if (self->front_end != NULL)
		g_clear_signal_handler(&self->stage_id, self->front_end);
	if (self->hooks != NULL && self->action_hook != 0)
		lf_hook_bus_disconnect(self->hooks, self->action_hook);
	self->action_hook = 0;
	g_clear_object(&self->hooks);
	drop_video(self);
	if (self->front_end != NULL && self->entered)
		lf_front_end_detach_ui(self->front_end);
	self->entered = FALSE;
}

/*
 * attach_ui:
 * The title menu and, for a front end begun in the chargen stage, the
 * creation windows.  Creation windows that cannot be built send the
 * player back to the title with the reason on its message line.
 */
static void
attach_ui(LfFrontEndState *self)
{
	g_autoptr(GError) error = NULL;

	if (self->game->ui == NULL || self->attach_failed)
		return;
	if (lf_front_end_get_ui(self->front_end) == self->game->ui)
		return;
	if (lf_front_end_attach_ui(self->front_end, self->game->ui, &error))
		return;
	g_warning("front end: menus: %s", error->message);
	if (lf_front_end_get_stage(self->front_end) == LF_FRONT_END_STAGE_CHARGEN) {
		lf_front_end_return_to_title(self->front_end);
		g_clear_error(&error);
		if (lf_front_end_attach_ui(self->front_end, self->game->ui, &error))
			return;
		g_warning("front end: menus: %s", error->message);
	}
	self->attach_failed = TRUE;
}

static void
lf_front_end_state_enter(LrgGameState *state)
{
	LfFrontEndState *self;

	self = LF_FRONT_END_STATE(state);
	if (self->entered)
		return;
	self->entered = TRUE;
	attach_ui(self);
	self->stage_id = g_signal_connect(self->front_end, "stage-changed",
	                                  G_CALLBACK(on_stage_changed), self);
	if (self->game->hooks != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(self->game->hooks);
		self->action_hook = lf_hook_bus_connect(self->hooks, LF_HOOK_INPUT_ACTION,
		                                        on_input_action, self, NULL,
		                                        LF_HOOK_PRIORITY_EARLY);
	}
	if (lf_front_end_get_stage(self->front_end) == LF_FRONT_END_STAGE_INTRO)
		start_intro(self);
}

static void
lf_front_end_state_exit(LrgGameState *state)
{
	leave(LF_FRONT_END_STATE(state));
}

static void
lf_front_end_state_update(
	LrgGameState *state,
	gdouble       delta
){
	LfFrontEndState *self;

	self = LF_FRONT_END_STATE(state);

	/* the skin and the windows exist only after the window started:
	 * a UI that was not ready at enter() attaches now */
	attach_ui(self);

	if (self->video != NULL) {
		g_autoptr(LrgGameState) video = NULL;

		video = (LrgGameState *)g_object_ref(self->video);
		self->in_video = TRUE;
		lrg_game_state_update(video, delta);
		self->in_video = FALSE;
		if (self->video_done) {
			drop_video(self);
			lf_front_end_intro_finished(self->front_end);
		}
	}
}

static void
lf_front_end_state_dispose(GObject *object)
{
	LfFrontEndState *self;

	self = LF_FRONT_END_STATE(object);
	leave(self);
	g_clear_object(&self->front_end);

	G_OBJECT_CLASS(lf_front_end_state_parent_class)->dispose(object);
}

static void
lf_front_end_state_class_init(LfFrontEndStateClass *klass)
{
	LrgGameStateClass *state_class;

	G_OBJECT_CLASS(klass)->dispose = lf_front_end_state_dispose;

	/* the window's draw_ui draws the screen; nothing in 3D */
	state_class = LRG_GAME_STATE_CLASS(klass);
	state_class->enter = lf_front_end_state_enter;
	state_class->exit = lf_front_end_state_exit;
	state_class->update = lf_front_end_state_update;
	state_class->draw = lf_game_state_noop;
}

static void
lf_front_end_state_init(LfFrontEndState *self)
{
	self->game = NULL;
	self->front_end = NULL;
	self->video = NULL;
	self->video_done = FALSE;
	self->in_video = FALSE;
	self->stage_id = 0;
	self->action_hook = 0;
	self->hooks = NULL;
	self->entered = FALSE;
	self->attach_failed = FALSE;
}

LrgGameState *
lf_front_end_state_new(
	LfGame     *game,
	LfFrontEnd *front_end
){
	LfFrontEndState *self;

	g_return_val_if_fail(LF_IS_GAME(game), NULL);
	g_return_val_if_fail(LF_IS_FRONT_END(front_end), NULL);

	self = (LfFrontEndState *)g_object_new(LF_TYPE_FRONT_END_STATE, NULL);
	self->game = game;
	self->front_end = (LfFrontEnd *)g_object_ref(front_end);
	lrg_game_state_set_name(LRG_GAME_STATE(self), "front-end");
	return LRG_GAME_STATE(self);
}

gboolean
lf_game_state_is_front_end(LrgGameState *state)
{
	return state != NULL && LF_IS_FRONT_END_STATE(state);
}

/*
 * lf_front_end_state_draw_ui:
 * Black under the menus (the title art and the creation windows are UI
 * frames drawn after this); the intro's current frame while it plays.
 */
void
lf_front_end_state_draw_ui(
	LfGame *game,
	gint    width,
	gint    height
){
	g_autoptr(GrlColor) black = NULL;
	LrgGameState *current;

	g_return_if_fail(LF_IS_GAME(game));

	black = grl_color_new(0, 0, 0, 255);
	grl_draw_rectangle(0, 0, width, height, black);
	if (game->window == NULL)
		return;
	current = lrg_game_template_get_current_state(LRG_GAME_TEMPLATE(game->window));
	if (current != NULL && LF_IS_FRONT_END_STATE(current) &&
	    LF_FRONT_END_STATE(current)->video != NULL)
		lf_video_state_draw_ui(LF_FRONT_END_STATE(current)->video, width, height);
}
