/*
 * lf-video-sequence.h - plays cinematics one after another
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U4.8 (m4-video).  The GPU-free half of a cinematic screen: the intro
 * (Daggerfall Unity's new game wizard plays ANIM0000.VID, ANIM0011.VID
 * and DAG2.VID one after another, each skippable), and later the main
 * quest's cutscenes and endings (M9).  It opens each name through the
 * VFS, skips missing or unreadable files, emits %LF_HOOK_VIDEO_STARTED
 * and %LF_HOOK_VIDEO_FINISHED per file and #LfVideoSequence::finished
 * once.  The windowed video state wraps it; headless runs and tests step
 * it with lf_video_sequence_advance().  See docs/media/video.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_VIDEO_SEQUENCE_H
#define LF_VIDEO_SEQUENCE_H

#include <glib-object.h>

#include "lf-types.h"
#include "vfs/lf-vfs.h"
#include "hooks/lf-hook-bus.h"
#include "media/lf-video-player.h"

G_BEGIN_DECLS

#define LF_TYPE_VIDEO_SEQUENCE (lf_video_sequence_get_type())
G_DECLARE_FINAL_TYPE(LfVideoSequence, lf_video_sequence, LF, VIDEO_SEQUENCE, GObject)

/**
 * LfVideoSequence:
 *
 * A list of cinematics played in order.  Signals:
 *
 * - #LfVideoSequence::video-started (#LfVideoPlayer): a file opened and
 *   became current (after %LF_HOOK_VIDEO_STARTED);
 * - #LfVideoSequence::video-finished (#LfVideoPlayer): it played out or
 *   was skipped (after %LF_HOOK_VIDEO_FINISHED);
 * - #LfVideoSequence::finished (gboolean skipped): the last one ended;
 *   emitted once.
 */

/**
 * lf_video_sequence_new:
 * @vfs: (nullable): where the files are read (ARENA2 and mod overlays);
 *   %NULL plays nothing (every file counts as missing)
 * @hooks: (nullable): the bus for %LF_HOOK_VIDEO_STARTED and
 *   %LF_HOOK_VIDEO_FINISHED
 * @names: (array zero-terminated=1): file names such as "ANIM0000.VID"
 *
 * Nothing opens until the first lf_video_sequence_advance().
 *
 * Returns: (transfer full): a new sequence
 */
LfVideoSequence *
lf_video_sequence_new(
	LfVfs               *vfs,
	LfHookBus           *hooks,
	const gchar * const *names
);

/**
 * lf_video_sequence_advance:
 * @self: an #LfVideoSequence
 * @dt: seconds to play
 *
 * Opens the next file when none is current (skipping missing and
 * unreadable ones), plays the current one for @dt, and moves on when it
 * ends.  A file that ends during @dt hands over on the next call, so
 * every cinematic shows at least one frame.  GPU-free.
 *
 * Returns: %TRUE while the sequence is not finished
 */
gboolean
lf_video_sequence_advance(
	LfVideoSequence *self,
	gdouble          dt
);

/**
 * lf_video_sequence_get_current:
 * @self: an #LfVideoSequence
 *
 * Returns: (transfer none) (nullable): the cinematic playing, or %NULL
 *   before the first advance and after the end
 */
LfVideoPlayer *
lf_video_sequence_get_current(LfVideoSequence *self);

/**
 * lf_video_sequence_get_index:
 * @self: an #LfVideoSequence
 *
 * Returns: the position in the name list of the current file (the
 *   name count once finished)
 */
guint
lf_video_sequence_get_index(LfVideoSequence *self);

/**
 * lf_video_sequence_get_played_count:
 * @self: an #LfVideoSequence
 *
 * Returns: how many files opened and started so far
 */
guint
lf_video_sequence_get_played_count(LfVideoSequence *self);

/**
 * lf_video_sequence_skip:
 * @self: an #LfVideoSequence
 *
 * Ends the current cinematic (any key or click); the next one starts
 * on the following advance.
 */
void
lf_video_sequence_skip(LfVideoSequence *self);

/**
 * lf_video_sequence_skip_all:
 * @self: an #LfVideoSequence
 *
 * Ends the current cinematic and drops the rest: the sequence finishes
 * on the following advance, skipped.
 */
void
lf_video_sequence_skip_all(LfVideoSequence *self);

/**
 * lf_video_sequence_is_finished:
 * @self: an #LfVideoSequence
 *
 * Returns: whether every file played, was skipped or was missing
 */
gboolean
lf_video_sequence_is_finished(LfVideoSequence *self);

/**
 * lf_video_sequence_was_skipped:
 * @self: an #LfVideoSequence
 *
 * Returns: whether the player skipped at least one cinematic
 */
gboolean
lf_video_sequence_was_skipped(LfVideoSequence *self);

/**
 * lf_video_sequence_release_gpu:
 * @self: an #LfVideoSequence
 *
 * Presentation: lf_video_player_release_gpu() on the current player
 * (finished players are released as they end).
 */
void
lf_video_sequence_release_gpu(LfVideoSequence *self);

G_END_DECLS

#endif /* LF_VIDEO_SEQUENCE_H */
