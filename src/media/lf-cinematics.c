/*
 * lf-cinematics.c - the session's queue of in-game cinematics
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 contract (U7.0, implemented here).  A plain FIFO of requests; the
 * head is "current".  Daggerfall Unity pushes a DaggerfallVidPlayerWindow
 * per quest "play video" (Questing/Actions/PlayVideo.cs, EndOnAnyKey
 * false) and per curse video (VampirismInfection.cs); the window stack
 * plays them in order while the game is paused.  Here the presentation
 * (LfGame) plays the current request and calls lf_cinematics_finish();
 * without a presenter lf_cinematics_update() ends them at once.
 */

#include "librefall.h"

#include <string.h>

/* one queued request */
typedef struct {
	guint              id;
	gchar            **names;      /* owned, NULL-terminated, >= 1 name */
	LfCinematicReason  reason;
	gboolean           skippable;
	gchar             *quest;      /* owned, nullable */
	guint              round;      /* lf_cinematics_update() round it was queued in */
} Request;

struct _LfCinematics {
	GObject     parent_instance;

	LfHookBus  *hooks;      /* owned, nullable */
	GQueue      queue;      /* Request *, head is current */
	GPtrArray  *history;    /* gchar *: first names of finished requests */
	guint       next_id;
	gboolean    presenter;
	guint       round;      /* lf_cinematics_update() calls so far */
};

G_DEFINE_FINAL_TYPE(LfCinematics, lf_cinematics, G_TYPE_OBJECT)

enum {
	SIGNAL_REQUESTED,
	SIGNAL_FINISHED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
request_free(gpointer data)
{
	Request *request;

	request = (Request *)data;
	if (request == NULL)
		return;
	g_strfreev(request->names);
	g_free(request->quest);
	g_free(request);
}

static void
lf_cinematics_dispose(GObject *object)
{
	LfCinematics *self;

	self = LF_CINEMATICS(object);
	g_queue_clear_full(&self->queue, request_free);
	g_clear_object(&self->hooks);

	G_OBJECT_CLASS(lf_cinematics_parent_class)->dispose(object);
}

static void
lf_cinematics_finalize(GObject *object)
{
	LfCinematics *self;

	self = LF_CINEMATICS(object);
	g_clear_pointer(&self->history, g_ptr_array_unref);

	G_OBJECT_CLASS(lf_cinematics_parent_class)->finalize(object);
}

static void
lf_cinematics_class_init(LfCinematicsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_cinematics_dispose;
	object_class->finalize = lf_cinematics_finalize;

	/*
	 * LfCinematics::requested:
	 * A request joined the queue.
	 */
	signals[SIGNAL_REQUESTED] = g_signal_new("requested", G_TYPE_FROM_CLASS(klass),
	                                         G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                         G_TYPE_NONE, 1, G_TYPE_UINT);

	/*
	 * LfCinematics::finished:
	 * A request ended (played, skipped or without a presenter).
	 */
	signals[SIGNAL_FINISHED] = g_signal_new("finished", G_TYPE_FROM_CLASS(klass),
	                                        G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                        G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_BOOLEAN);
}

static void
lf_cinematics_init(LfCinematics *self)
{
	g_queue_init(&self->queue);
	self->history = g_ptr_array_new_with_free_func(g_free);
	self->next_id = 1;
	self->presenter = FALSE;
}

LfCinematics *
lf_cinematics_new(LfHookBus *hooks)
{
	LfCinematics *self;

	g_return_val_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfCinematics *)g_object_new(LF_TYPE_CINEMATICS, NULL);
	if (hooks != NULL)
		self->hooks = (LfHookBus *)g_object_ref(hooks);
	return self;
}

/* the queued request of @id, or NULL */
static Request *
find_request(
	LfCinematics *self,
	guint         id
){
	GList *link;

	for (link = self->queue.head; link != NULL; link = link->next) {
		Request *request;

		request = (Request *)link->data;
		if (request->id == id)
			return request;
	}
	return NULL;
}

/*
 * emit_hook:
 * quest-video before the request is queued; TRUE when a handler
 * consumed it (the request is then skipped).
 */
static gboolean
emit_hook(
	LfCinematics        *self,
	guint                id,
	const gchar * const *names,
	LfCinematicReason    reason,
	gboolean             skippable,
	const gchar         *quest
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *joined = NULL;

	if (self->hooks == NULL ||
	    lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_QUEST_VIDEO) == 0)
		return FALSE;
	joined = g_strjoinv(",", (gchar **)names);
	event = lf_hook_event_new(LF_HOOK_QUEST_VIDEO);
	lf_hook_event_set_int(event, "id", (gint64)id);
	lf_hook_event_set_string(event, "video", names[0]);
	lf_hook_event_set_string(event, "videos", joined);
	lf_hook_event_set_string(event, "reason",
	                         lf_enum_to_nick(LF_TYPE_CINEMATIC_REASON, (gint)reason));
	lf_hook_event_set_boolean(event, "skippable", skippable);
	lf_hook_event_set_string(event, "quest", quest != NULL ? quest : "");
	return lf_hook_bus_emit(self->hooks, event);
}

/*
 * lf_cinematics_request:
 * Empty name lists and empty names are programming errors.  The id is
 * taken before the hook so a consumed request still has one in the
 * hook's fields.
 */
guint
lf_cinematics_request(
	LfCinematics        *self,
	const gchar * const *names,
	LfCinematicReason    reason,
	gboolean             skippable,
	const gchar         *quest
){
	Request *request;
	guint id;

	g_return_val_if_fail(LF_IS_CINEMATICS(self), 0);
	g_return_val_if_fail(names != NULL && names[0] != NULL && names[0][0] != '\0', 0);

	id = self->next_id++;
	if (self->next_id == 0)
		self->next_id = 1;

	/* --- a handler may skip it (mods, the certification scripts) --- */
	if (emit_hook(self, id, names, reason, skippable, quest)) {
		g_ptr_array_add(self->history, g_strdup(names[0]));
		g_debug("cinematics: %s (%s) skipped by a quest-video handler", names[0],
		        lf_enum_to_nick(LF_TYPE_CINEMATIC_REASON, (gint)reason));
		return 0;
	}

	/* --- queued --- */
	request = g_new0(Request, 1);
	request->id = id;
	request->names = g_strdupv((gchar **)names);
	request->reason = reason;
	request->skippable = skippable != FALSE;
	request->quest = g_strdup(quest);
	request->round = self->round;
	/* an ending's cinematic plays after the other quest videos of its
	 * round: S0000016 sets the ending (its task, video 14 for Gothryd)
	 * before the Crux's own task plays video 3 in the same quest tick;
	 * Daggerfall Unity pushes a window per video and shows the last
	 * pushed first, so the player sees video 3, then the ending */
	if (reason != LF_CINEMATIC_REASON_ENDING) {
		GList *link;

		for (link = self->queue.head; link != NULL; link = link->next) {
			Request *queued;

			queued = (Request *)link->data;
			if (queued->reason == LF_CINEMATIC_REASON_ENDING && queued->round == self->round) {
				g_queue_insert_before(&self->queue, link, request);
				break;
			}
		}
		if (link != NULL) {
			g_signal_emit(self, signals[SIGNAL_REQUESTED], 0, id);
			return id;
		}
	}
	g_queue_push_tail(&self->queue, request);
	g_signal_emit(self, signals[SIGNAL_REQUESTED], 0, id);
	return id;
}

guint
lf_cinematics_request_video(
	LfCinematics      *self,
	gint               number,
	LfCinematicReason  reason,
	const gchar       *quest
){
	g_autofree gchar *name = NULL;
	const gchar *names[2];

	g_return_val_if_fail(LF_IS_CINEMATICS(self), 0);

	if (number < 0 || number > 9999)
		return 0;
	name = g_strdup_printf("ANIM%04d.VID", number);
	names[0] = name;
	names[1] = NULL;
	return lf_cinematics_request(self, names, reason, FALSE, quest);
}

guint
lf_cinematics_get_current(LfCinematics *self)
{
	Request *head;

	g_return_val_if_fail(LF_IS_CINEMATICS(self), 0);

	head = (Request *)g_queue_peek_head(&self->queue);
	return head != NULL ? head->id : 0;
}

guint
lf_cinematics_get_pending_count(LfCinematics *self)
{
	g_return_val_if_fail(LF_IS_CINEMATICS(self), 0);

	return self->queue.length;
}

const gchar * const *
lf_cinematics_get_names(
	LfCinematics *self,
	guint         id
){
	Request *request;

	g_return_val_if_fail(LF_IS_CINEMATICS(self), NULL);

	request = find_request(self, id);
	return request != NULL ? (const gchar * const *)request->names : NULL;
}

LfCinematicReason
lf_cinematics_get_reason(
	LfCinematics *self,
	guint         id
){
	Request *request;

	g_return_val_if_fail(LF_IS_CINEMATICS(self), LF_CINEMATIC_REASON_SCRIPT);

	request = find_request(self, id);
	return request != NULL ? request->reason : LF_CINEMATIC_REASON_SCRIPT;
}

gboolean
lf_cinematics_get_skippable(
	LfCinematics *self,
	guint         id
){
	Request *request;

	g_return_val_if_fail(LF_IS_CINEMATICS(self), FALSE);

	request = find_request(self, id);
	return request != NULL && request->skippable;
}

const gchar *
lf_cinematics_get_quest(
	LfCinematics *self,
	guint         id
){
	Request *request;

	g_return_val_if_fail(LF_IS_CINEMATICS(self), NULL);

	request = find_request(self, id);
	return request != NULL ? request->quest : NULL;
}

/*
 * lf_cinematics_finish:
 * The request leaves the queue before the signal, so a handler that
 * queues another one (a quest reacting to the end) appends after the
 * remaining ones.
 */
void
lf_cinematics_finish(
	LfCinematics *self,
	guint         id,
	gboolean      skipped
){
	Request *head;

	g_return_if_fail(LF_IS_CINEMATICS(self));

	head = (Request *)g_queue_peek_head(&self->queue);
	if (head == NULL || head->id != id) {
		g_debug("cinematics: finish of %u ignored (current %u)", id,
		        head != NULL ? head->id : 0u);
		return;
	}
	g_queue_pop_head(&self->queue);
	g_ptr_array_add(self->history, g_strdup(head->names[0]));
	request_free(head);
	g_signal_emit(self, signals[SIGNAL_FINISHED], 0, id, skipped != FALSE);
}

void
lf_cinematics_set_presenter(
	LfCinematics *self,
	gboolean      present
){
	g_return_if_fail(LF_IS_CINEMATICS(self));

	self->presenter = present != FALSE;
}

gboolean
lf_cinematics_has_presenter(LfCinematics *self)
{
	g_return_val_if_fail(LF_IS_CINEMATICS(self), FALSE);

	return self->presenter;
}

gboolean
lf_cinematics_is_holding(LfCinematics *self)
{
	g_return_val_if_fail(LF_IS_CINEMATICS(self), FALSE);

	return self->presenter && self->queue.length > 0;
}

/*
 * lf_cinematics_update:
 * Without a presenter: finish every request in order.  A handler of
 * ::finished may queue more; those finish in the same call.
 */
void
lf_cinematics_update(LfCinematics *self)
{
	guint guard;

	g_return_if_fail(LF_IS_CINEMATICS(self));

	self->round++;
	/* a handler queueing forever must not hang the tick */
	guard = 0;
	while (!self->presenter && self->queue.length > 0 && guard < 64) {
		lf_cinematics_finish(self, lf_cinematics_get_current(self), FALSE);
		guard++;
	}
}

GPtrArray *
lf_cinematics_get_history(LfCinematics *self)
{
	g_return_val_if_fail(LF_IS_CINEMATICS(self), NULL);

	return self->history;
}

void
lf_cinematics_clear(LfCinematics *self)
{
	g_return_if_fail(LF_IS_CINEMATICS(self));

	g_queue_clear_full(&self->queue, request_free);
	g_ptr_array_set_size(self->history, 0);
}
