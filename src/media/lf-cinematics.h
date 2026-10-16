/*
 * lf-cinematics.h - the session's queue of in-game cinematics
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 contract (U7.0).  Every cinematic that plays during a game (a
 * quest's "play video", a curse's dream, the vampire's death, the main
 * quest's endings, a script's request) goes through one GPU-free queue
 * the session owns.  The windowed game presents the queue with its video
 * state (Daggerfall Unity's DaggerfallVidPlayerWindow with EndOnAnyKey
 * false for quests and curses); headless runs and runs without a
 * presenter finish each request on the next tick, so scripts and tests
 * see the same order of events either way.  See docs/media/cinematics.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CINEMATICS_H
#define LF_CINEMATICS_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "hooks/lf-hook-bus.h"

G_BEGIN_DECLS

#define LF_TYPE_CINEMATICS (lf_cinematics_get_type())
G_DECLARE_FINAL_TYPE(LfCinematics, lf_cinematics, LF, CINEMATICS, GObject)

/**
 * LfCinematics:
 *
 * A first-in, first-out queue of cinematic requests.  Each request is a
 * list of ARENA2 file names (VID or FLC) played one after another, with
 * a reason (#LfCinematicReason), the quest that asked (if any) and
 * whether a key may skip it.
 *
 * Signals:
 *
 * - #LfCinematics::requested (guint id): a request joined the queue
 *   (after %LF_HOOK_QUEST_VIDEO was not consumed);
 * - #LfCinematics::finished (guint id, gboolean skipped): a request
 *   ended (the presenter played it, a key skipped it, or it finished
 *   without a presenter); emitted before the next one becomes current.
 *
 * While a presenter is attached (lf_cinematics_set_presenter()) the head
 * of the queue waits for lf_cinematics_finish(); the simulation holds
 * meanwhile (lf_cinematics_is_holding()).  Without one,
 * lf_cinematics_update() finishes every queued request at once.
 * Single-threaded, GPU-free.
 */

/**
 * lf_cinematics_new:
 * @hooks: (nullable): the bus for %LF_HOOK_QUEST_VIDEO
 *
 * Returns: (transfer full): an empty queue without a presenter
 */
LfCinematics *
lf_cinematics_new(LfHookBus *hooks);

/**
 * lf_cinematics_request:
 * @self: an #LfCinematics
 * @names: (array zero-terminated=1): file names ("ANIM0005.VID"); at
 *   least one
 * @reason: why it plays
 * @skippable: %TRUE when any key may skip it (quests and curses pass
 *   %FALSE, as Daggerfall Unity does)
 * @quest: (nullable): the quest that asked, for the hook and the logs
 *
 * Emits %LF_HOOK_QUEST_VIDEO (fields `id` (int), `video` (the first
 * name), `videos` (comma separated), `reason` (#LfCinematicReason nick),
 * `skippable` (bool), `quest` (string, "" when none)).  A consuming
 * handler skips the request: nothing is queued and 0 is returned (the
 * request counts as finished, skipped, for lf_cinematics_get_history()).
 * Otherwise the request joins the queue and #LfCinematics::requested is
 * emitted.  Since the M7 integration a request that is not an ending's
 * joins before an ending's cinematic queued in the same round (since
 * the last lf_cinematics_update()), so an ending plays after the quest
 * videos of its tick, as the player sees them in Daggerfall Unity.
 *
 * Returns: the request's id (> 0), or 0 when a handler consumed it
 */
guint
lf_cinematics_request(
	LfCinematics        *self,
	const gchar * const *names,
	LfCinematicReason    reason,
	gboolean             skippable,
	const gchar         *quest
);

/**
 * lf_cinematics_request_video:
 * @self: an #LfCinematics
 * @number: a classic video number (a quest's "play video 5": 5)
 * @reason: why it plays
 * @quest: (nullable): the quest that asked
 *
 * lf_cinematics_request() of "ANIM%04d.VID", not skippable.
 *
 * Returns: the request's id, or 0 when consumed or @number is out of
 *   0 .. 9999
 */
guint
lf_cinematics_request_video(
	LfCinematics      *self,
	gint               number,
	LfCinematicReason  reason,
	const gchar       *quest
);

/**
 * lf_cinematics_get_current:
 * @self: an #LfCinematics
 *
 * Returns: the id of the request at the head of the queue, 0 when empty
 */
guint
lf_cinematics_get_current(LfCinematics *self);

/**
 * lf_cinematics_get_pending_count:
 * @self: an #LfCinematics
 *
 * Returns: requests queued, the current one included
 */
guint
lf_cinematics_get_pending_count(LfCinematics *self);

/**
 * lf_cinematics_get_names:
 * @self: an #LfCinematics
 * @id: a queued request
 *
 * Returns: (transfer none) (array zero-terminated=1) (nullable): its
 *   file names, %NULL for an unknown or finished id
 */
const gchar * const *
lf_cinematics_get_names(
	LfCinematics *self,
	guint         id
);

/**
 * lf_cinematics_get_reason:
 * @self: an #LfCinematics
 * @id: a queued request
 *
 * Returns: its reason (%LF_CINEMATIC_REASON_SCRIPT for an unknown id)
 */
LfCinematicReason
lf_cinematics_get_reason(
	LfCinematics *self,
	guint         id
);

/**
 * lf_cinematics_get_skippable:
 * @self: an #LfCinematics
 * @id: a queued request
 *
 * Returns: whether a key may skip it (%FALSE for an unknown id)
 */
gboolean
lf_cinematics_get_skippable(
	LfCinematics *self,
	guint         id
);

/**
 * lf_cinematics_get_quest:
 * @self: an #LfCinematics
 * @id: a queued request
 *
 * Returns: (transfer none) (nullable): the quest that asked
 */
const gchar *
lf_cinematics_get_quest(
	LfCinematics *self,
	guint         id
);

/**
 * lf_cinematics_finish:
 * @self: an #LfCinematics
 * @id: the current request
 * @skipped: a key skipped it (or its files were missing)
 *
 * Ends the current request: it leaves the queue, joins the history and
 * #LfCinematics::finished is emitted.  An id that is not the current
 * one is ignored (a presenter that lost track cannot end another one).
 */
void
lf_cinematics_finish(
	LfCinematics *self,
	guint         id,
	gboolean      skipped
);

/**
 * lf_cinematics_set_presenter:
 * @self: an #LfCinematics
 * @present: %TRUE while a window plays the queue
 *
 * The windowed game attaches itself when it starts presenting a session
 * and detaches at shutdown.  Detaching leaves the queue to
 * lf_cinematics_update().
 */
void
lf_cinematics_set_presenter(
	LfCinematics *self,
	gboolean      present
);

/**
 * lf_cinematics_has_presenter:
 * @self: an #LfCinematics
 *
 * Returns: whether a window plays the queue
 */
gboolean
lf_cinematics_has_presenter(LfCinematics *self);

/**
 * lf_cinematics_is_holding:
 * @self: an #LfCinematics
 *
 * Returns: %TRUE while a presenter has a request to play: the window
 *   does not step the session meanwhile
 */
gboolean
lf_cinematics_is_holding(LfCinematics *self);

/**
 * lf_cinematics_update:
 * @self: an #LfCinematics
 *
 * The session's tick: without a presenter every queued request finishes
 * now (not skipped), in order.  With a presenter nothing happens.
 */
void
lf_cinematics_update(LfCinematics *self);

/**
 * lf_cinematics_get_history:
 * @self: an #LfCinematics
 *
 * The first file name of every finished request, oldest first (the
 * certification scripts read it through lf.test.cinematics()).  Requests
 * a hook handler consumed are listed too.
 *
 * Returns: (transfer none) (element-type utf8): the history
 */
GPtrArray *
lf_cinematics_get_history(LfCinematics *self);

/**
 * lf_cinematics_clear:
 * @self: an #LfCinematics
 *
 * Drops the queue (no #LfCinematics::finished) and the history: a new
 * game or a load.
 */
void
lf_cinematics_clear(LfCinematics *self);

G_END_DECLS

#endif /* LF_CINEMATICS_H */
