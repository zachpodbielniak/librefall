/*
 * lf-video-sequence.c - plays cinematics one after another
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U4.8 (m4-video).  The order and the skipping follow Daggerfall
 * Unity's DaggerfallStartNewGameWizard and DaggerfallVidPlayerWindow
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop): each
 * cinematic is its own window, any key ends it and the next one opens;
 * a file that cannot be opened is logged and passed over.  See
 * docs/media/video.org.
 */

#include "librefall.h"

enum {
	SIGNAL_VIDEO_STARTED,
	SIGNAL_VIDEO_FINISHED,
	SIGNAL_FINISHED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfVideoSequence {
	GObject        parent_instance;

	LfVfs         *vfs;       /* nullable */
	LfHookBus     *hooks;     /* nullable */
	gchar        **names;
	guint          count;
	guint          next;      /* the next name to open */
	guint          index;     /* the name of the current player */
	guint          played;
	LfVideoPlayer *current;   /* nullable */
	gboolean       finished;
	gboolean       skipped;
};

G_DEFINE_FINAL_TYPE(LfVideoSequence, lf_video_sequence, G_TYPE_OBJECT)

static void
lf_video_sequence_dispose(GObject *object)
{
	LfVideoSequence *self;

	self = LF_VIDEO_SEQUENCE(object);
	g_clear_object(&self->current);
	g_clear_object(&self->vfs);
	g_clear_object(&self->hooks);

	G_OBJECT_CLASS(lf_video_sequence_parent_class)->dispose(object);
}

static void
lf_video_sequence_finalize(GObject *object)
{
	LfVideoSequence *self;

	self = LF_VIDEO_SEQUENCE(object);
	g_strfreev(self->names);

	G_OBJECT_CLASS(lf_video_sequence_parent_class)->finalize(object);
}

static void
lf_video_sequence_class_init(LfVideoSequenceClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_video_sequence_dispose;
	object_class->finalize = lf_video_sequence_finalize;

	/* a file opened and became current */
	signals[SIGNAL_VIDEO_STARTED] =
		g_signal_new("video-started", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
		             0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_VIDEO_PLAYER);

	/* the current file played out or was skipped */
	signals[SIGNAL_VIDEO_FINISHED] =
		g_signal_new("video-finished", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
		             0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_VIDEO_PLAYER);

	/* the whole list ended; the argument is "skipped" */
	signals[SIGNAL_FINISHED] =
		g_signal_new("finished", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
		             0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_BOOLEAN);
}

static void
lf_video_sequence_init(LfVideoSequence *self)
{
	self->vfs = NULL;
	self->hooks = NULL;
	self->names = NULL;
	self->count = 0;
	self->next = 0;
	self->index = 0;
	self->played = 0;
	self->current = NULL;
	self->finished = FALSE;
	self->skipped = FALSE;
}

LfVideoSequence *
lf_video_sequence_new(
	LfVfs               *vfs,
	LfHookBus           *hooks,
	const gchar * const *names
){
	LfVideoSequence *self;

	g_return_val_if_fail(vfs == NULL || LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(names != NULL, NULL);

	self = (LfVideoSequence *)g_object_new(LF_TYPE_VIDEO_SEQUENCE, NULL);
	if (vfs != NULL)
		self->vfs = (LfVfs *)g_object_ref(vfs);
	if (hooks != NULL)
		self->hooks = (LfHookBus *)g_object_ref(hooks);
	self->names = g_strdupv((gchar **)names);
	self->count = g_strv_length(self->names);
	return self;
}

/* ------------------------------------------------------------------ */

/* video-started: name, width, height, duration */
static void
emit_started(
	LfVideoSequence *self,
	LfVideoPlayer   *player
){
	g_autoptr(LfHookEvent) event = NULL;
	guint width;
	guint height;

	if (self->hooks != NULL &&
	    lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_VIDEO_STARTED) > 0) {
		lf_video_player_get_size(player, &width, &height);
		event = lf_hook_event_new(LF_HOOK_VIDEO_STARTED);
		lf_hook_event_set_string(event, "name", lf_video_player_get_name(player));
		lf_hook_event_set_int(event, "width", (gint64)width);
		lf_hook_event_set_int(event, "height", (gint64)height);
		lf_hook_event_set_double(event, "duration", lf_video_player_get_duration(player));
		lf_hook_bus_emit(self->hooks, event);
	}
	g_signal_emit(self, signals[SIGNAL_VIDEO_STARTED], 0, player);
}

/* video-finished: name, skipped, position */
static void
emit_finished(
	LfVideoSequence *self,
	LfVideoPlayer   *player
){
	g_autoptr(LfHookEvent) event = NULL;

	if (self->hooks != NULL &&
	    lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_VIDEO_FINISHED) > 0) {
		event = lf_hook_event_new(LF_HOOK_VIDEO_FINISHED);
		lf_hook_event_set_string(event, "name", lf_video_player_get_name(player));
		lf_hook_event_set_boolean(event, "skipped", lf_video_player_was_skipped(player));
		lf_hook_event_set_double(event, "position", lf_video_player_get_position(player));
		lf_hook_bus_emit(self->hooks, event);
	}
	g_signal_emit(self, signals[SIGNAL_VIDEO_FINISHED], 0, player);
}

/* the current player ended: report it and let it go */
static void
retire_current(LfVideoSequence *self)
{
	g_autoptr(LfVideoPlayer) player = NULL;

	player = (LfVideoPlayer *)g_steal_pointer(&self->current);
	if (lf_video_player_was_skipped(player))
		self->skipped = TRUE;
	lf_video_player_release_gpu(player);
	emit_finished(self, player);
}

/* opens the next readable name; FALSE when none is left */
static gboolean
open_next(LfVideoSequence *self)
{
	while (self->next < self->count) {
		g_autoptr(GError) error = NULL;
		LfVideoPlayer *player;
		const gchar *name;
		guint index;

		index = self->next++;
		name = self->names[index];
		if (self->vfs == NULL) {
			g_debug("video %s: no data files; skipped", name);
			continue;
		}
		player = lf_video_player_new_from_vfs(self->vfs, name, &error);
		if (player == NULL) {
			/* a missing cinematic is normal (a trimmed install);
			 * a broken one is worth a warning */
			if (g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND))
				g_debug("video %s: missing; skipped", name);
			else
				g_warning("video %s: %s; skipped", name, error->message);
			continue;
		}
		self->current = player;
		self->index = index;
		self->played++;
		emit_started(self, player);
		return TRUE;
	}
	return FALSE;
}

gboolean
lf_video_sequence_advance(
	LfVideoSequence *self,
	gdouble          dt
){
	gboolean playing;

	g_return_val_if_fail(LF_IS_VIDEO_SEQUENCE(self), FALSE);

	if (self->finished)
		return FALSE;

	/* hold a reference: signal handlers may drop the owner's */
	g_object_ref(self);

	/* 1. a player that ended (last call or a skip) hands over */
	if (self->current != NULL && lf_video_player_is_finished(self->current))
		retire_current(self);

	/* 2. nothing playing: the next file shows its first frame now */
	if (self->current == NULL) {
		if (!open_next(self)) {
			self->finished = TRUE;
			self->index = self->count;
			g_signal_emit(self, signals[SIGNAL_FINISHED], 0, self->skipped);
		}
	} else {
		/* 3. play on */
		lf_video_player_advance(self->current, dt);
	}

	playing = !self->finished;
	g_object_unref(self);
	return playing;
}

LfVideoPlayer *
lf_video_sequence_get_current(LfVideoSequence *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_SEQUENCE(self), NULL);

	return self->current;
}

guint
lf_video_sequence_get_index(LfVideoSequence *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_SEQUENCE(self), 0);

	if (self->finished)
		return self->count;
	return self->index;
}

guint
lf_video_sequence_get_played_count(LfVideoSequence *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_SEQUENCE(self), 0);

	return self->played;
}

void
lf_video_sequence_skip(LfVideoSequence *self)
{
	g_return_if_fail(LF_IS_VIDEO_SEQUENCE(self));

	if (self->current != NULL)
		lf_video_player_skip(self->current);
}

void
lf_video_sequence_skip_all(LfVideoSequence *self)
{
	g_return_if_fail(LF_IS_VIDEO_SEQUENCE(self));

	if (self->finished)
		return;
	if (self->current != NULL)
		lf_video_player_skip(self->current);
	self->next = self->count;
	self->skipped = TRUE;
}

gboolean
lf_video_sequence_is_finished(LfVideoSequence *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_SEQUENCE(self), TRUE);

	return self->finished;
}

gboolean
lf_video_sequence_was_skipped(LfVideoSequence *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_SEQUENCE(self), FALSE);

	return self->skipped;
}

void
lf_video_sequence_release_gpu(LfVideoSequence *self)
{
	g_return_if_fail(LF_IS_VIDEO_SEQUENCE(self));

	if (self->current != NULL)
		lf_video_player_release_gpu(self->current);
}
