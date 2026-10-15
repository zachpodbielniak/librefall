/*
 * lf-front-end.c - intro, title menu, character creation, then the game
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0): the stage machine is real.  Character creation
 * calls U4.2's LfChargen; while that is a contract stub
 * (LF_ERROR_NOT_IMPLEMENTED) the quick-start character is used instead,
 * a tolerance integration removes.  The windowed states live in
 * lf-front-end-states.c (U4.7) and lf-video-state.c (U4.8).
 */

#include "librefall.h"

static const gchar * const intro_videos[] = {
	"ANIM0000.VID",
	"ANIM0011.VID",
	"DAG2.VID",
	NULL
};

enum {
	SIGNAL_STAGE_CHANGED,
	SIGNAL_GAME_STARTED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfFrontEnd {
	GObject          parent_instance;

	LfSession       *session;   /* owned */
	LfChargen       *chargen;   /* owned, nullable */
	LfFrontEndStage  stage;
};

G_DEFINE_FINAL_TYPE(LfFrontEnd, lf_front_end, G_TYPE_OBJECT)

const gchar * const *
lf_front_end_get_intro_videos(void)
{
	return intro_videos;
}

LfFrontEndStage
lf_front_end_resolve_first_stage(LfConfig *config)
{
	gboolean intro;
	gboolean skip_intro;
	gboolean quick;
	gboolean skip_chargen;

	g_return_val_if_fail(LF_IS_CONFIG(config), LF_FRONT_END_STAGE_GAME);

	g_object_get(config,
	             "video-intro", &intro,
	             "start-skip-intro", &skip_intro,
	             "start-quick-character", &quick,
	             "start-skip-chargen", &skip_chargen,
	             NULL);
	if (!skip_intro)
		return intro ? LF_FRONT_END_STAGE_INTRO : LF_FRONT_END_STAGE_TITLE;
	if (quick || skip_chargen)
		return LF_FRONT_END_STAGE_GAME;
	return LF_FRONT_END_STAGE_CHARGEN;
}

static void
drop_chargen(LfFrontEnd *self)
{
	if (self->chargen == NULL)
		return;
	g_signal_handlers_disconnect_by_data(self->chargen, self);
	g_clear_object(&self->chargen);
}

static void
lf_front_end_dispose(GObject *object)
{
	LfFrontEnd *self;

	self = LF_FRONT_END(object);
	drop_chargen(self);
	g_clear_object(&self->session);

	G_OBJECT_CLASS(lf_front_end_parent_class)->dispose(object);
}

static void
lf_front_end_class_init(LfFrontEndClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_front_end_dispose;

	/* documented in lf-front-end.h */
	signals[SIGNAL_STAGE_CHANGED] = g_signal_new("stage-changed",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, LF_TYPE_FRONT_END_STAGE);
	signals[SIGNAL_GAME_STARTED] = g_signal_new("game-started",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 0);
}

static void
lf_front_end_init(LfFrontEnd *self)
{
	self->session = NULL;
	self->chargen = NULL;
	self->stage = LF_FRONT_END_STAGE_INTRO;
}

LfFrontEnd *
lf_front_end_new(LfSession *session)
{
	LfFrontEnd *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfFrontEnd *)g_object_new(LF_TYPE_FRONT_END, NULL);
	self->session = (LfSession *)g_object_ref(session);
	return self;
}

LfSession *
lf_front_end_get_session(LfFrontEnd *self)
{
	g_return_val_if_fail(LF_IS_FRONT_END(self), NULL);

	return self->session;
}

LfFrontEndStage
lf_front_end_get_stage(LfFrontEnd *self)
{
	g_return_val_if_fail(LF_IS_FRONT_END(self), LF_FRONT_END_STAGE_GAME);

	return self->stage;
}

LfChargen *
lf_front_end_get_chargen(LfFrontEnd *self)
{
	g_return_val_if_fail(LF_IS_FRONT_END(self), NULL);

	return self->chargen;
}

static void
set_stage(
	LfFrontEnd      *self,
	LfFrontEndStage  stage
){
	if (self->stage == stage)
		return;
	self->stage = stage;
	g_signal_emit(self, signals[SIGNAL_STAGE_CHANGED], 0, (gint)stage);
}

gboolean
lf_front_end_begin(
	LfFrontEnd  *self,
	GError     **error
){
	LfFrontEndStage first;

	g_return_val_if_fail(LF_IS_FRONT_END(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	first = lf_front_end_resolve_first_stage(lf_session_get_config(self->session));
	if (first == LF_FRONT_END_STAGE_INTRO || first == LF_FRONT_END_STAGE_TITLE) {
		/* the initial stage is INTRO: entering TITLE notifies */
		self->stage = LF_FRONT_END_STAGE_INTRO;
		set_stage(self, first);
		return TRUE;
	}
	return lf_front_end_new_game(self, error);
}

void
lf_front_end_intro_finished(LfFrontEnd *self)
{
	g_return_if_fail(LF_IS_FRONT_END(self));

	if (self->stage == LF_FRONT_END_STAGE_INTRO)
		set_stage(self, LF_FRONT_END_STAGE_TITLE);
}

/* LfChargen::finished: the character starts the game */
static void
on_chargen_finished(
	LfChargen           *chargen,
	LfCharacterDocument *document,
	gpointer             user_data
){
	LfFrontEnd *self;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfCharacterDocument) held = NULL;

	(void)chargen;
	self = LF_FRONT_END(user_data);
	held = lf_character_document_ref(document);
	if (!lf_front_end_start_game(self, held, &error))
		g_warning("front end: the new game failed: %s", error->message);
}

/* LfChargen::cancelled: back to the title menu */
static void
on_chargen_cancelled(
	LfChargen *chargen,
	gpointer   user_data
){
	(void)chargen;
	lf_front_end_return_to_title(LF_FRONT_END(user_data));
}

/* a contract stub of character creation: the quick start for now */
static gboolean
quick_fallback(
	LfFrontEnd  *self,
	GError      *cause,
	GError     **error
){
	g_debug("front end: character creation unavailable (%s); quick-start character",
	        cause->message);
	drop_chargen(self);
	return lf_front_end_start_game(self, NULL, error);
}

gboolean
lf_front_end_new_game(
	LfFrontEnd  *self,
	GError     **error
){
	g_autoptr(GError) local = NULL;
	LfConfig *config;
	gboolean quick;
	gboolean skip_chargen;

	g_return_val_if_fail(LF_IS_FRONT_END(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->stage == LF_FRONT_END_STAGE_GAME) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the game runs already");
		return FALSE;
	}
	config = lf_session_get_config(self->session);
	g_object_get(config,
	             "start-quick-character", &quick,
	             "start-skip-chargen", &skip_chargen,
	             NULL);
	if (quick)
		return lf_front_end_start_game(self, NULL, error);

	drop_chargen(self);
	self->chargen = lf_chargen_new(self->session);
	if (!lf_chargen_load_data(self->chargen, &local)) {
		if (g_error_matches(local, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED))
			return quick_fallback(self, local, error);
		drop_chargen(self);
		g_propagate_prefixed_error(error, g_steal_pointer(&local), "character creation: ");
		return FALSE;
	}

	if (skip_chargen) {
		LfCharacterDocument *document;

		document = lf_chargen_roll_random(self->chargen, &local);
		if (document == NULL) {
			if (g_error_matches(local, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED))
				return quick_fallback(self, local, error);
			drop_chargen(self);
			g_propagate_prefixed_error(error, g_steal_pointer(&local),
			                           "random character: ");
			return FALSE;
		}
		{
			g_autoptr(LfCharacterDocument) held = NULL;
			gboolean ok;

			held = lf_character_document_ref(document);
			ok = lf_front_end_start_game(self, held, error);
			return ok;
		}
	}

	g_signal_connect(self->chargen, "finished", G_CALLBACK(on_chargen_finished), self);
	g_signal_connect(self->chargen, "cancelled", G_CALLBACK(on_chargen_cancelled), self);
	set_stage(self, LF_FRONT_END_STAGE_CHARGEN);
	return TRUE;
}

gboolean
lf_front_end_start_game(
	LfFrontEnd           *self,
	LfCharacterDocument  *character,
	GError              **error
){
	g_autoptr(LfNewGameOptions) options = NULL;

	g_return_val_if_fail(LF_IS_FRONT_END(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	options = lf_new_game_options_new_from_config(lf_session_get_config(self->session));
	if (character != NULL) {
		options->quick_character = FALSE;
		lf_new_game_options_set_character(options, character);
	} else {
		options->quick_character = TRUE;
	}
	if (!lf_new_game_start(self->session, options, error))
		return FALSE;

	drop_chargen(self);
	set_stage(self, LF_FRONT_END_STAGE_GAME);
	g_signal_emit(self, signals[SIGNAL_GAME_STARTED], 0);
	return TRUE;
}

gboolean
lf_front_end_load_game(
	LfFrontEnd   *self,
	const gchar  *slot,
	GError      **error
){
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_FRONT_END(self), FALSE);
	g_return_val_if_fail(slot != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	save = lf_session_get_save_game(self->session);
	if (save == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "this session has no save games");
		return FALSE;
	}
	if (!lf_save_game_load(save, slot, error))
		return FALSE;

	drop_chargen(self);
	set_stage(self, LF_FRONT_END_STAGE_GAME);
	g_signal_emit(self, signals[SIGNAL_GAME_STARTED], 0);
	return TRUE;
}

void
lf_front_end_return_to_title(LfFrontEnd *self)
{
	g_return_if_fail(LF_IS_FRONT_END(self));

	if (self->stage == LF_FRONT_END_STAGE_GAME)
		return;
	drop_chargen(self);
	set_stage(self, LF_FRONT_END_STAGE_TITLE);
}

void
lf_front_end_quit(LfFrontEnd *self)
{
	g_return_if_fail(LF_IS_FRONT_END(self));

	lf_session_request_quit(self->session, 0);
}
